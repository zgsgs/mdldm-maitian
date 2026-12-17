# 给 Agent 的安装说明：麦田卡

你在帮用户把麦田卡（ESP32-C3 桌面小屏）装好并连上他的麦田。按顺序做，每一步做完自己验证，遇到需要用户决定或用户动手的地方停下来问。

## 0. 先确认

- 用户的麦田已经装好并在跑（`node src/hub.mjs status` 或打开麦田网页能看到）。没有就先按仓库根目录的 `agent-install.md` 装麦田。
- 板子型号：默认适配 FoloToy AI passport（ESP32-C3，240×320 ST7789）。用户是别的板子时，先问清芯片和屏幕型号；ESP32-C3 + ST7789 只需要改 `firmware/main/board.h` 的引脚并自己编译，其他芯片或屏幕需要移植，先告诉用户工作量再做。
- 板子用能传数据的 USB 线插在电脑上。macOS 是 `/dev/cu.usbmodem*`，Linux 是 `/dev/ttyACM*`，Windows 在设备管理器里看 COM 口（之后命令前设 `CARD_PORT=COM3`）。找不到串口就让用户换根线或按住 BOOT 键再插。

## 1. 麦田这边

1. 读用户的 `config.json`：
   - `web.widgetToken` 没有就生成一串 32 位以上的随机字符写进去。**不要把这串口令打印到对话里**，后面直接从文件读。
   - 问用户：只在家里同一个 Wi-Fi 下用，还是出门也要用？
     - 只在家：`web.host` 设成 `"0.0.0.0"`，麦田卡的地址是 `http://<这台电脑的局域网 IP>:<web.port，默认 8787>`。macOS 用 `ipconfig getifaddr en0` 查 IP，建议用户在路由器里给这台电脑固定 IP。
     - 出门也用：用麦田自带的隧道（`config.json` 的 `tunnel`），地址是隧道域名。没配过隧道就先问用户要不要配。
2. 改完配置重启麦田，用 `curl -s -o /dev/null -w '%{http_code}' -H "x-widget-token: <口令>" <地址>/api/widget` 验证返回 200。

## 2. 刷固件

1. `pip install esptool pyserial`（没有 Python 就先装 Python 3）。
2. **先备份原厂固件**，告诉用户备份文件放在哪：
   `python -m esptool --chip esp32c3 read_flash 0 0x800000 backup-factory.bin`
   备份失败就停下，不要继续刷。
3. 刷入：
   - 默认适配的板子：`python -m esptool --chip esp32c3 -b 460800 write_flash 0x0 dist/maitian-card-esp32c3-8MB.bin`
   - 改过 `board.h` 的：装 ESP-IDF 5.3+，`cd firmware && idf.py set-target esp32c3 && idf.py build flash`
4. 刷完板子会自动重启，屏幕应该出现「麦田」和第一屏，底部提示「未设置 Wi-Fi」。

## 3. 写配置

在 `devices/maitian-card` 目录下执行（每条命令会回 `#OK ...`，回 `#ERR` 就按提示改）：

```bash
python tools/card.py cmd 'wifi 0 <WiFi名> <WiFi密码>'
python tools/card.py cmd 'host <第 1 步的地址>'
python tools/card.py cmd 'token <widgetToken>'
python tools/card.py cmd 'pin <收入页密码>'
python tools/card.py cmd 'reboot' 3
python tools/card.py cmd 'info'
```

- Wi-Fi 名和密码问用户要；Wi-Fi 名里有空格的目前不支持，让用户换一个网络或改名。
- 收入页密码问用户想用什么：3～8 位，只能是 U（上键）D（下键）O（确认键）。用户不在乎就别改默认值，但要告诉他默认是 `UUDDO`。
- 只支持 2.4GHz Wi-Fi。

## 4. 验证

1. 等 30 秒，`python tools/card.py cmd 'info'`，`up=1` 表示 Wi-Fi 已连上。
2. `python tools/card.py shot card.png` 截一张屏，看第一屏的粉丝数和麦田大屏是否一致。底部写的是「xx:xx 更新」就成功了；写的是原因（未设置 Wi-Fi / 未设置麦田 host / 未设置口令 / 口令不对 / 连不上麦田）就按原因回到对应步骤。
3. 把截图给用户看，告诉他：上下键切页，收入页按密码解锁；想刷回原厂就用 `backup-factory.bin` 从 0x0 刷回去。
