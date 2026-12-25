import sys
import time
import datetime
import serial
from serial.tools import list_ports

LOG = r"D:\ESP project\xiaozhi-esp32-main\qc_servo\servo_monitor.log"

port = None
if len(sys.argv) > 1:
    port = sys.argv[1]
else:
    ports = [p.device for p in list_ports.comports()]
    if ports:
        port = ports[0]

if not port:
    print("没有找到串口，请插好 USB 后重试")
    sys.exit(1)

print("串口监视中: %s  115200  8N1" % port)
print("舵机测试会循环: 停止 1500us -> 正转 500us 1.5s -> 停止 -> 反转 2500us 1.5s -> 停止")
print("按 Ctrl+C 退出\n")

s = serial.Serial(port, 115200, timeout=0.3)
s.dtr = True
s.rts = False

f = open(LOG, "a", encoding="utf-8")
f.write("\n===== %s =====\n" % datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S"))
f.flush()

buf = b""
try:
    while True:
        chunk = s.read(4096)
        if not chunk:
            continue
        buf += chunk
        while b"\n" in buf:
            line, buf = buf.split(b"\n", 1)
            text = line.replace(b"\r", b"").decode("utf-8", "ignore")
            if not text:
                continue
            stamp = datetime.datetime.now().strftime("%H:%M:%S")
            out = "[%s] %s" % (stamp, text)
            print(out, flush=True)
            f.write(text + "\n")
            f.flush()
except KeyboardInterrupt:
    pass
finally:
    s.close()
    f.close()
    print("\n已退出")
