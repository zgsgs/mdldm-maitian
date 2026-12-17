# 麦田卡 · 桌面上常亮的麦田

<p align="center"><img src="docs/preview.png" alt="麦田卡预览" /></p>

一块 ESP32-C3 小屏，连上 Wi-Fi 后每隔几分钟从你的麦田拉一次汇总数据，放在桌上一直亮着。数据来源和手机小组件是同一个只读接口（`/api/widget`），只能看到汇总数字，打不开麦田别的页面。

五屏，按上下键切换：

1. **全网粉丝**：今日、近 7 天涨粉，下面是各平台占比
2. **各平台粉丝**：小红书、B站、抖音、X、视频号、YouTube
3. **最新一期**：全平台播放和互动
4. **站点**：注册用户、近 7 天注册和 VIP（没接站点就不显示数据）
5. **收入**：默认锁着，显示一个二维码（手机扫一下打开麦田）；按确认键输入按键密码后显示近 7 天收入，离开这页自动上锁

> 最省事的装法：把这个目录的链接丢给你的 AI Agent（Claude Code、Codex 等），说「照着 AGENT_INSTALL.md 帮我装麦田卡」。下面是给自己动手的人看的。

## 硬件

| 项目 | 说明 |
|---|---|
| 已适配 | FoloToy AI passport（ESP32-C3，2 寸 240×320 ST7789 屏，三键，带电池电量计） |
| 其他板子 | ESP32-C3 + 240×320 ST7789 屏都能跑：改 `firmware/main/board.h` 里的引脚；按键是 ADC 分压读法，按键接法不同要改 `main.c` 的按键部分 |
| 线 | 能传数据的 USB-C 线 |

## 一、麦田这边：开一个只读口令

`config.json` 的 `web` 里加一行（和手机小组件共用，已经配过就跳过）：

```json
"widgetToken": "随便一串字符，越长越好"
```

麦田卡要能连到你的麦田，二选一：

- **同一个 Wi-Fi 下用**：`web` 里加 `"host": "0.0.0.0"`，重启麦田。地址就是 `http://电脑的局域网 IP:8787`
- **出门也能用**：开麦田自带的隧道（见主 README），地址就是你的隧道域名

## 二、刷固件

不想编译，直接刷编好的固件（`dist/maitian-card-esp32c3-8MB.bin`）：

```bash
pip install esptool
# 先备份板子上原来的固件（想刷回原厂时用）
python -m esptool --chip esp32c3 read_flash 0 0x800000 backup-factory.bin
# 刷麦田卡
python -m esptool --chip esp32c3 -b 460800 write_flash 0x0 dist/maitian-card-esp32c3-8MB.bin
```

自己编译（ESP-IDF 5.3 及以上）：

```bash
cd firmware
idf.py set-target esp32c3
idf.py build flash
```

## 三、配网和口令

插着 USB，用串口工具写配置（`pip install pyserial`）：

```bash
python tools/card.py cmd 'wifi 0 你的WiFi名 你的WiFi密码'     # 最多存 3 个：序号 0/1/2；名字里不能有空格
python tools/card.py cmd 'host http://192.168.1.10:8787'       # 或者隧道域名，比如 maitian.example.com（默认 https）
python tools/card.py cmd 'token 上面那串 widgetToken'
python tools/card.py cmd 'pin UUDDO'                           # 收入页密码：3～8 位，U=上 D=下 O=确认，建议改掉
python tools/card.py cmd 'reboot'
python tools/card.py cmd 'info'                                # 看一下配置写进去没有
```

屏幕右上角的小绿点亮了、底部显示「xx:xx 更新」就是连上了。连不上时底部会写原因：未设置 Wi-Fi、未设置麦田 host、未设置口令、口令不对、连不上麦田。

其他串口指令：`page <0-4>` 切页、`refresh` 立刻刷新、`sleep <0|1>` 无操作时是否熄屏、`shot` 截屏（`python tools/card.py shot out.png`）。

## 文件

```
firmware/        ESP-IDF 工程（main/main.c 是全部逻辑，board.h 是引脚）
dist/            编好的完整固件，从 0x0 刷
tools/card.py    串口配置 / 截屏工具
tools/gen-fonts.sh  改了界面文字、出现缺字时重新生成字体
```

## 字体

屏幕上的中文和数字用的是 [Noto Sans SC（思源黑体）](https://fonts.google.com/noto/specimen/Noto+Sans+SC)，SIL Open Font License 1.1，只打包了界面用到的字。
