# 基于小智 AI 的智能茶仓环境监测与语音助手

> 本项目基于开源项目 [xiaozhi-esp32](https://github.com/78/xiaozhi-esp32) 二次开发，围绕**福鼎白茶仓储**场景，在 ESP32-S3 语音助手的基础上加入温湿度/光照采集、OLED 环境看板、舵机控制与语音播报提醒，并通过 MCP 工具让大模型能够直接查询和操作茶仓外设。

![C++](https://img.shields.io/badge/C%2B%2B-ESP--IDF-4e7282) ![Platform](https://img.shields.io/badge/ESP32--S3-xiaozhi--esp32-2f6f5e) ![License](https://img.shields.io/badge/License-MIT%20%2F%20Apache--2.0-555)

## 项目简介

福鼎白茶的存放对温湿度、光照和含水率很敏感（成品茶含水率建议控制在 7% 以内，相对湿度不超过 60%，温度 20～25℃）。本项目把一块 ESP32-S3 开发板做成茶仓里的“智能存茶管家”：

- **会说话**：沿用 xiaozhi-esp32 的流式 ASR → LLM → TTS 语音链路，唤醒后可直接用语音询问茶仓环境；
- **会看茶仓**：DHT11 采集温湿度，光敏电阻采集光照，SSD1306 OLED 实时显示环境看板；
- **会判断**：内置存茶条件、晒茶时机判断逻辑，超标时蜂鸣器提醒；
- **能动手**：通过 MCP 工具向大模型开放状态查询、存茶检查、晒茶判断、光照校准、定时器/倒计时、蜂鸣器和看板显隐等能力；
- **有茶文化**：配有“茶囡囡”人设提示词与福鼎白茶仓储知识库，回答贴合存茶常识，读数只来自传感器工具返回值。

## 功能特性

| 模块 | 说明 |
| --- | --- |
| 语音交互 | xiaozhi-esp32 原生语音对话（WebSocket / MQTT+UDP），离线唤醒、OLED 表情显示 |
| 环境采集 | DHT11 温湿度（单总线时序驱动）、光敏电阻 ADC 采样与明暗百分比换算 |
| 本地显示 | OLED 环境看板：温度、湿度、光照、状态提示 |
| 执行外设 | 蜂鸣器报警、舵机控制，支持按键与语音触发 |
| MCP 工具 | `self.tea.get_status`、`check_storage`、`check_sunlight`、`calibrate_light`、`sun_timer`、`beep`、`set_light_reverse`、`show_dashboard`、`hide_dashboard` |
| 特色文档 | 茶仓知识库（`docs/茶仓知识库.md`）、人设提示词（`白茶仓储-人设提示词.md`）、系统说明 HTML 与使用手册 |
| 外设自检工程 | `qc_dht11`（DHT11 采集自检）、`qc_servo`（舵机自检与上位机监控）、`qc_sr04_servo`（超声波 + 舵机自检） |

## 硬件与引脚

开发板选用 xiaozhi 的 **Bread Compact WiFi（面包板）** 方案，主控 ESP32-S3：

| 外设 | GPIO | 备注 |
| --- | --- | --- |
| DHT11 数据脚 | GPIO21 | 温湿度 |
| 光敏电阻 | GPIO1 | ADC1_CH0 |
| 舵机 PWM | GPIO38 | LEDC |
| 蜂鸣器 | GPIO13 | 超标报警 |
| OLED | SDA GPIO41 / SCL GPIO42 | 128×32 / 128×64 / SH1106 可选 |
| 麦克风 I2S | WS 4 / SCK 5 / DIN 6 | 16 kHz |
| 扬声器 I2S | DOUT 7 / BCLK 15 / LRCK 16 | 24 kHz |
| 按键 | BOOT 0 / TOUCH 47 / VOL+ 40 / VOL- 39 | 唤醒与音量 |

> 引脚定义见 `main/boards/bread-compact-wifi/config.h`，可按实际接线调整。

## 目录结构

```text
.
├── main/
│   ├── boards/bread-compact-wifi/
│   │   ├── compact_wifi_board.cc   # 板级初始化，挂载 TeaStorage
│   │   ├── tea_storage.cc/.h       # 茶仓环境采集、看板、报警与 MCP 工具
│   │   └── config.h                # 音频/显示/茶仓外设引脚
│   ├── display/                    # OLED 显示（含环境看板绘制）
│   └── ...                         # xiaozhi-esp32 原有音频、协议、MCP 等代码
├── docs/
│   ├── 茶仓知识库.md               # 福鼎白茶仓储知识库
│   └── ...                         # xiaozhi-esp32 原有开发文档
├── partitions/v2/16m.csv           # 16MB 分区表
├── scripts/local_ota_server.py     # 局域网 OTA 测试脚本
├── qc_dht11/                       # DHT11 采集自检工程
├── qc_servo/                       # 舵机自检 + 监控脚本
├── qc_sr04_servo/                  # 超声波 + 舵机自检工程
├── 白茶仓储-人设提示词.md
├── 白茶仓储环境监测系统-系统说明文档.html
├── 白茶仓储环境监测系统-使用手册.html
├── 智能存茶管家-系统说明文档.docx
└── README_upstream.md              # xiaozhi-esp32 原作者 README
```

## 快速开始

环境：ESP-IDF v5.3+（与 xiaozhi-esp32 一致）、ESP32-S3 开发板、USB 数据线。

```bash
# 1. 克隆仓库
git clone https://github.com/Nide2003/xiaozhi-tea-warehouse.git
cd xiaozhi-tea-warehouse

# 2. 设置目标芯片
idf.py set-target esp32s3

# 3. 选择板型与显示类型（默认已选 Bread Compact WiFi / SSD1306 128x32）
idf.py menuconfig
#   Xiaozhi Assistant -> Board Type -> Bread Compact WiFi (面包板)
#   Xiaozhi Assistant -> OLED Type  -> 按实际屏幕选择

# 4. 编译、烧录、查看日志
idf.py build
idf.py -p COMx flash monitor
```

首次开机后按 xiaozhi-esp32 原有流程配网（Wi-Fi 热点配网 / BluFi）并绑定智能体配置；`sdkconfig`、`build/`、`managed_components/`、`dependencies.lock` 均由本地生成，已通过 `.gitignore` 排除，无需提交。

外设自检工程位于 `qc_dht11/`、`qc_servo/`、`qc_sr04_servo/`，各自带有 `build.ps1` 或监视脚本，可单独烧录验证传感器与舵机。

## 使用示例

对设备说“茶仓现在怎么样”，模型会调用 `self.tea.get_status` 读取温湿度与光照并回答；问“现在适合存茶吗”调用 `self.tea.check_storage`；问“今天能晒茶吗”调用 `self.tea.check_sunlight`。具体话术、存茶标准和人设规则见 `docs/茶仓知识库.md` 与 `白茶仓储-人设提示词.md`。

## 说明与致谢

- 本项目基于 [78/xiaozhi-esp32](https://github.com/78/xiaozhi-esp32) 修改，遵循其原始开源许可（见 `LICENSE`），上游英文说明保留在 `README_upstream.md`，中文/日文说明保留在 `README_zh.md` / `README_ja.md`。
- 板级外设、茶仓业务逻辑、人设提示词与知识库、自检工程及配套文档为本人二次开发内容。
- 仓库不包含任何 Wi-Fi 密码、API 密钥或设备配置；运行日志、编译产物与课设报告文件均未纳入版本管理。