# ESP32-C3 温度监控（ESP-IDF）

DS18B20 + SSD1306 + BOOT 按键，每 10 分钟记录温度，连续 3 次高于 -13℃ 向服务器 POST 报警 JSON。

## 接线

| 外设 | 引脚 | 接到开发板 | GPIO |
|---|---|---|---|
| DS18B20 | VCC(3.3V) | SPIHD | GPIO12（代码拉高供电） |
| DS18B20 | DATA | SPIWP | GPIO13 |
| DS18B20 | GND | GND | - |
| SSD1306 | SDA | GPIO3 | GPIO3 |
| SSD1306 | SCL | GPIO4 | GPIO4 |
| SSD1306 | VCC/GND | 3.3V / GND | - |
| BOOT 键 | 板载 | GPIO9 | GPIO9 |

硬件注意：
1. **DS18B20 DATA 与 3.3V 之间建议接 4.7kΩ 上拉电阻**（代码已开内部弱上拉，短线可勉强工作，但不稳定时务必加外部上拉）。
2. **GPIO12/13 是 ESP32-C3 的 flash SPIHD/SPIWP 复用脚**。只有 flash 不占用这两个脚的板子（如采用封装内 flash 且 HD/WP 悬空的 C3 核心板）才能这样接。本工程已默认 DIO flash 模式；**如果烧录后板子反复重启无法运行，说明你的模组 flash 占用了 GPIO12/13，必须把 DS18B20 改接到其他空闲 GPIO**（改 main.c 顶部两个宏即可）。
3. DS18B20 由 GPIO12 供电：转换时电流约 1.5mA，GPIO 驱动能力足够；若读数异常可把 VCC 改接板上 3.3V，代码无需改动（GPIO12 保持输出高即可）。

## 功能逻辑

- 平时屏幕熄屏（SSD1306 发送 Display OFF，非断电）。
- 按一次 BOOT：读温度 → 亮屏显示（如 `-13.5C`）→ 5 秒后自动熄屏；5 秒内再按会重新计时。
- 每 10 分钟自动采样一次，串口日志输出 `RECORD temp=...`（TAG: temp_monitor）。
- 连续 3 次采样 > -13.0℃：向 `APP_ALARM_URL` POST 报警 JSON，然后计数清零重新累计；温度回到阈值以下也会清零。读取失败会打断连续计数。

报警 JSON 示例：

```json
{
  "device": "esp32c3-temp",
  "event": "high_temp_alarm",
  "temp": -12.5,
  "threshold": -13.0,
  "consecutive": 3,
  "uptime_s": 1800
}
```

## 编译烧录（ESP-IDF v5.1+）

```bash
idf.py set-target esp32c3
idf.py menuconfig   # 进入 "温度监控配置"：填 WiFi SSID/密码、报警 URL、阈值
idf.py build flash monitor
```

- WiFi 不配置则只记录温度、不报警（串口会提示）。
- 报警地址默认 `http://192.168.1.1/alarm`，路径请按你的服务器实际接口修改。
- 阈值默认 -130（即 -13.0℃，单位 0.1℃）。

## 文件说明

- `main/main.c`：按键/定时器/采样调度、WiFi、HTTP 报警
- `main/ds18b20.c/h`：GPIO 位操作 1-Wire 驱动（含 CRC 校验、85℃ 上电默认值过滤）
- `main/ssd1306.c/h`：I2C SSD1306 驱动（128x64，内置数字字模）
- `main/Kconfig.projbuild`：WiFi / URL / 阈值配置项
