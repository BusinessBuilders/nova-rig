# M5Stack GPU Monitor

Arduino sketch for M5Stack Basic that displays GPU stats from the monitor server.

## Setup

1. Install Arduino IDE with ESP32 board support
2. Install libraries: M5Stack, ArduinoJson (v7)
3. Copy `config.h.example` to `config.h` and fill in:
   - WiFi SSID and password
   - Server IP (nova-rig LAN address)
   - Server port (default 5555)
   - Poll interval in ms (default 2000)
4. Select board: M5Stack-Core-ESP32
5. Upload sketch

## Display

Button A cycles through screens:

| Screen | Content |
|--------|---------|
| Bars | All 8 GPUs with utilization bars and color-coded temps |
| GPU 0-7 | Detailed view for each GPU (temp, util, VRAM, power, fan) |
| Summary | Aggregate stats, total power, hottest GPU |

Button B: Force refresh
Button C: Toggle dark/light theme

## Temp Colors

- Green: < 60°C
- Yellow: 60-80°C
- Red: > 80°C

## Error States

- **WiFi Lost**: Shows reconnect screen, retries every 5 seconds
- **Server unreachable**: Shows last known data with "STALE" indicator, retries every poll interval
- **Boot with no server**: Shows server IP and retries every 5 seconds until reachable
