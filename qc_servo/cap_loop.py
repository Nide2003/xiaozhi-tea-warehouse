import serial, time, datetime, io
out = io.open(r"D:\ESP project\xiaozhi-esp32-main\qc_servo\live_wake.log", "w", encoding="utf-8")
s = serial.Serial("COM4", 115200, timeout=0.2)
s.dtr = True
s.rts = False
buf = b""
end = time.time() + 90
while time.time() < end:
    c = s.read(4096)
    if not c:
        continue
    buf += c
    while b"\n" in buf:
        line, buf = buf.split(b"\n", 1)
        t = line.replace(b"\r", b"").decode("utf-8", "ignore")
        if t.strip():
            out.write("[%s] %s\n" % (datetime.datetime.now().strftime("%H:%M:%S"), t))
            out.flush()
s.close()
out.close()
