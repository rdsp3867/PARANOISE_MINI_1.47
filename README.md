# PARANOISE 5.0 - PlatformIO Quick Commands

## Build and Upload
```bash
cd C:\Users\dpott\Documents\PlatformIO\Projects\PARANOISE
pio run --target upload --upload-port COM4
```

## Just Build (no upload)
```bash
pio run
```

## Open Serial Monitor
```bash
pio device monitor --port COM4 --baud 115200
```

## Clean Build
```bash
pio run --target clean
pio run
```

## Build with Verbose Output
```bash
pio run -v
```

## Update Libraries
```bash
pio pkg update
```

## Quick Upload Script
Just double-click: `upload.bat`

---

## What You Should See on Display

1. **Blue flash** - Proves display is working
2. **PARANOISE 5.0** - Title at top
3. **101.5 MHz** - Default frequency (large cyan text)
4. **Signal bar** - Color-coded signal strength
5. **Volume indicator** - Shows current volume
6. **Commands** - Instructions at bottom

---

## Serial Commands

Type these in the serial monitor:

| Command | Action |
|---------|--------|
| `t` | Test display (flash red/green/blue) |
| `+` | Seek up to next FM station |
| `-` | Seek down to previous station |
| `u` | Tune up 0.1 MHz |
| `d` | Tune down 0.1 MHz |
| `s` | Show current status |
| `0-9` | Set volume (0=quiet, 9=loud) |
| `i` | Re-initialize radio |

---

## Troubleshooting

### Display is black
1. Press **RESET button** on ESP32
2. Check backlight: GPIO 14 should be HIGH (3.3V)
3. Try test command: type `t` in serial monitor
4. Check serial output for error messages

### Wrong colors
Edit `platformio.ini` line 36:
```ini
-DTFT_RGB_ORDER=0  ; Try 0 instead of 1
```
Then rebuild and upload.

### Display upside down
Edit `src/main.cpp` line 89:
```cpp
tft.setRotation(2);  // Try 0, 1, 2, or 3
```

### Radio not working
1. Type `i` in serial monitor to re-init
2. Check I2C connections: GPIO 47 (SDA), GPIO 48 (SCL)
3. Check SI4703 power and reset pin (GPIO 1)

### Won't compile
```bash
pio run --target clean
pio pkg update
pio run
```

---

## Pin Reference

**Display (SPI)**
- LCD_RST = GPIO 9
- LCD_CLK = GPIO 10
- LCD_DC = GPIO 11
- LCD_CS = GPIO 12
- LCD_DIN = GPIO 13
- LCD_BL = GPIO 14

**Radio (I2C)**
- SI4703_RST = GPIO 1
- I2C_SDA = GPIO 47
- I2C_SCL = GPIO 48

---

## Success!

Your ESP32-S3 is now running PARANOISE 5.0 with:
- ✅ Fixed display initialization
- ✅ ST7789 driver configured
- ✅ SI4703 FM radio support
- ✅ Serial commands
- ✅ Visual feedback

Enjoy! 🎉
