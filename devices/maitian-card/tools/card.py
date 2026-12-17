#!/usr/bin/env python3
"""麦田卡串口工具： card.py cmd '<指令>' [等待秒]  |  card.py shot <输出.png>  |  card.py log [秒]"""
import sys, time, glob, os, serial
# 串口：环境变量 CARD_PORT 优先，否则自动找第一个 USB 串口（macOS /dev/cu.usbmodem*，Linux /dev/ttyACM*）
PORT = os.environ.get("CARD_PORT") or next(iter(sorted(glob.glob("/dev/cu.usbmodem*") + glob.glob("/dev/ttyACM*"))), None)
if not PORT:
    sys.exit("没找到麦田卡：用 USB 线插上电脑；Windows 请设置 CARD_PORT=COM3 这样的端口名")
def open_():
    s = serial.Serial(PORT, 115200, timeout=0.2)
    return s
def read(s, secs, until=None):
    t = time.time(); b = b""
    while time.time() - t < secs:
        b += s.read(65536)
        if until and until in b: break
    return b.decode("utf-8", "replace")
a = sys.argv[1:]
s = open_()
if a[0] == "cmd":
    s.write((a[1] + "\n").encode()); print("\n".join(l for l in read(s, float(a[2]) if len(a) > 2 else 1.5).split("\n") if l.startswith("#") or "maitian" in l))
elif a[0] == "log":
    print(read(s, float(a[1]) if len(a) > 1 else 5))
elif a[0] == "shot":
    from PIL import Image
    s.reset_input_buffer(); s.write(b"shot\n")
    txt = read(s, 25, b"#SHOTEND")
    im = Image.new("RGB", (240, 320))
    for l in txt.split("\n"):
        if not l.startswith("#SHOT "): continue
        p = l.split(); x1, y1, x2, y2 = map(int, p[1:5]); d = bytes.fromhex(p[5]); w = x2 - x1 + 1; i = 0
        for y in range(y1, y2 + 1):
            for x in range(x1, x2 + 1):
                v = d[i] | d[i + 1] << 8; i += 2
                im.putpixel((x, y), ((v >> 11) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31))
    im.resize((480, 640), Image.NEAREST).save(a[1]); print("saved", a[1])
