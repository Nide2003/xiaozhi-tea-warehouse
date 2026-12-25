import serial, time

s = serial.Serial("COM4", 115200, timeout=0.2)
s.dtr = True
s.rts = False

end = time.time() + 120
with open(r"D:\ESP project\xiaozhi-esp32-main\live_log5.txt", "w", encoding="utf-8") as f:
    while time.time() < end:
        data = s.read(8192)
        if data:
            f.write(data.decode("utf-8", "ignore"))
            f.flush()
s.close()
