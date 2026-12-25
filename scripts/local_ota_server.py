#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
局域网 OTA 服务，配合 xiaozhi-esp32 的 Ota::CheckVersion() / Ota::Upgrade() 使用。

设备请求流程：
  1. POST(或 GET) http://<PC-IP>:<port>/xiaozhi/ota/  -> 返回固件版本与下载地址
  2. GET  http://<PC-IP>:<port>/xiaozhi.bin          -> 下载 app 镜像

用法：
  python scripts/local_ota_server.py --bin build/xiaozhi.bin --version 2.2.7
  python scripts/local_ota_server.py --bin build/xiaozhi.bin --version 2.2.7 --force

注意：--bin 必须是 app 镜像（build/xiaozhi.bin），不是 merge 出来的整包 bin。
"""

import argparse
import json
import os
import socket
import sys
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

BIN_PATH = ""
VERSION = "0.0.0"
FORCE = 0
PORT = 8000
LAN_IP = "127.0.0.1"


def lan_ip() -> str:
    """取本机在局域网中的地址（不实际发包）"""
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("8.8.8.8", 80))
        return s.getsockname()[0]
    except OSError:
        return "127.0.0.1"
    finally:
        s.close()


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    server_version = "LocalOta/1.0"

    # ---------- 工具 ----------
    def _send_json(self, obj, code=200):
        body = json.dumps(obj, ensure_ascii=False).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def _log_device(self):
        did = self.headers.get("Device-Id", "-")
        cid = self.headers.get("Client-Id", "-")
        ua = self.headers.get("User-Agent", "-")
        print(f"  Device-Id={did}  Client-Id={cid}  UA={ua}", flush=True)

    # ---------- 版本检查 ----------
    def do_POST(self):
        length = int(self.headers.get("Content-Length") or 0)
        body = self.rfile.read(length) if length else b""
        self._check(body)

    def do_GET(self):
        if self.path.rstrip("/").endswith("ota"):
            self._check(b"")
        elif self.path.startswith("/xiaozhi.bin"):
            self._send_bin()
        else:
            self.send_error(404)

    def _check(self, body: bytes):
        print(f"[{time.strftime('%H:%M:%S')}] 版本检查 {self.path}", flush=True)
        self._log_device()
        if body:
            try:
                info = json.loads(body)
                app = info.get("application", {})
                print(f"  设备当前版本: {app.get('version')}  board: {app.get('board_name')}", flush=True)
            except Exception:
                pass

        resp = {
            "firmware": {
                "version": VERSION,
                "url": f"http://{LAN_IP}:{PORT}/xiaozhi.bin",
                "force": FORCE,
            },
            # 顺手给设备对个时，不需要可以删掉这一段
            "server_time": {
                "timestamp": int(time.time() * 1000),
                "timezone_offset": 480,  # 分钟，东八区
            },
        }
        print(f"  -> 返回固件 {VERSION}  {resp['firmware']['url']}", flush=True)
        self._send_json(resp)

    # ---------- 固件下载 ----------
    def _send_bin(self):
        size = os.path.getsize(BIN_PATH)
        print(f"[{time.strftime('%H:%M:%S')}] 开始下载固件 {os.path.basename(BIN_PATH)} ({size} 字节)", flush=True)
        with open(BIN_PATH, "rb") as f:
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", str(size))
            self.end_headers()
            sent = 0
            try:
                while True:
                    chunk = f.read(64 * 1024)
                    if not chunk:
                        break
                    self.wfile.write(chunk)
                    sent += len(chunk)
            except (BrokenPipeError, ConnectionResetError):
                print("  连接被断开（设备中途取消）", flush=True)
                return
        print(f"  下载完成 {sent}/{size}", flush=True)

    def log_message(self, fmt, *args):
        pass  # 关掉默认访问日志


def main():
    global BIN_PATH, VERSION, FORCE, PORT, LAN_IP

    p = argparse.ArgumentParser()
    p.add_argument("--bin", default="build/xiaozhi.bin")
    p.add_argument("--version", default="0.0.0")
    p.add_argument("--force", action="store_true")
    p.add_argument("--port", type=int, default=8000)
    args = p.parse_args()

    BIN_PATH = os.path.abspath(args.bin)
    if not os.path.isfile(BIN_PATH):
        sys.exit(f"找不到固件: {BIN_PATH}")
    VERSION = args.version
    FORCE = 1 if args.force else 0
    PORT = args.port
    LAN_IP = lan_ip()

    size_mb = os.path.getsize(BIN_PATH) / 1024 / 1024
    print(f"固件  : {BIN_PATH} ({size_mb:.2f} MB)")
    print(f"版本  : {VERSION}   force={FORCE}")
    print(f"地址  : http://{LAN_IP}:{PORT}/xiaozhi/ota/")
    print("Ctrl+C 退出\n")

    if size_mb > 3.5:
        print("警告: 固件超过 3.5MB，会写不下 ota_0/ota_1 分区(0x380000)\n")

    ThreadingHTTPServer(("0.0.0.0", PORT), Handler).serve_forever()


if __name__ == "__main__":
    main()
