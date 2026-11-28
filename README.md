# Uno Intruder Guard v4.0

A standalone, Bluetooth-controlled PIR intruder alarm and telemetry system built on the **Arduino Uno R3**. It communicates wirelessly with an Android smartphone over an **HC-05 Bluetooth Classic** serial link and stores a **7-day rotating analytics window** plus **350 bit-packed event logs** directly in the ATmega328P's built-in 1 KB EEPROM using a wear-leveled ring buffer.

---

## Overview & Features

* **Non-Blocking State Machine:** Powered by `millis()` timers so Bluetooth commands (`DISARM`, `SILENCE`, `STATUS`) respond instantaneously even while the siren is active or during exit countdowns.
* **Exit Delay & Stealth Mode:** Includes a 10-second exit countdown upon arming and a `STEALTH` toggle that suppresses the piezo siren while continuing to push silent alerts to your phone.
* **7-Day Rotating Analytics Window:** Automatically tracks hourly trigger counts (`24 hours × 7 days`) and rotates out the oldest day at midnight—or on demand—with zero external RTC or SD card hardware required.
* **Wear-Leveled EEPROM Ring Buffer:** Eliminates fixed index/counter addresses that cause premature flash wear. Uses a rotating 2-bit generation tag across 350 bit-packed 2-byte log slots (`~35 million` write cycles before wear-out) and `EEPROM.update()` to minimize erase cycles.
* **Software Clock Sync:** Syncs wall-clock time (`TIME HH:MM:SS`) from your phone over Bluetooth to timestamp alerts and bucket events by hour.

---

## Hardware Required

| Component | Qty | Notes |
| :--- | :---: | :--- |
| **Arduino Uno R3** | 1 | ATmega328P (DIP or SMD) |
| **HC-05 Bluetooth Module** | 1 | 6-pin Bluetooth Classic SPP breakout board |
| **HC-SR501 PIR Motion Sensor** | 1 | Passive infrared motion detector |
| **Passive Piezo Buzzer** | 1 | Driven via `tone()` / `noTone()` |
| **1kΩ Resistor** | 1 | Voltage divider (Uno TX → HC-05 RX) |
| **2.2kΩ Resistor** | 1 | Voltage divider (HC-05 RX → GND) |
| **Breadboard & Jumper Wires** | — | Male-to-female & male-to-male |

---

## Wiring & Pinout

`SoftwareSerial` is used on pins **D2** and **D3** so the HC-05 does not interfere with USB sketch uploads on `D0`/`D1`.

### 1. Component Connections

| Module | Module Pin | Arduino Uno R3 Pin | Notes |
| :--- | :--- | :--- | :--- |
| **HC-SR501 PIR** | `VCC` | `5V` | Located on the side with the protection diode |
| **HC-SR501 PIR** | `OUT` | `D4` | Middle pin (3.3V digital signal) |
| **HC-SR501 PIR** | `GND` | `GND` | Located on the side with the 16-pin IC |
| **Passive Buzzer** | `+` (Long leg) | `D8` | No series resistor required for 5V piezo |
| **Passive Buzzer** | `-` (Short leg) | `GND` | — |
| **HC-05 Bluetooth** | `VCC` | `5V` | — |
| **HC-05 Bluetooth** | `GND` | `GND` | — |
| **HC-05 Bluetooth** | `TXD` | `D2` | Direct connection (`3.3V` read safely by Uno) |
| **HC-05 Bluetooth** | `RXD` | `D3` *(via divider)* | **Do not connect directly to 5V** |

### 2. HC-05 Voltage Divider (`D3` → `RXD`)

Because the HC-05 `RXD` pin operates at **3.3V logic**, step down the Uno's `5V` TX signal to `~3.44V` using the `1kΩ` and `2.2kΩ` resistors:

```text
Uno D3 ────[ 1kΩ Resistor ]────┬──── HC-05 RXD
                               │
                       [ 2.2kΩ Resistor ]
                               │
                            Uno GND
```

---

## Getting Started

### 1. Hardware Calibration (HC-SR501)
1. **Allow warm-up:** The HC-SR501 requires **30–60 seconds** after power-up to stabilize to ambient infrared levels.
2. **Adjust potentiometers:** Turn both orange potentiometers on the bottom edge of the PIR board counter-clockwise to start with minimum hold time (`~2.5s`) and moderate range, then adjust sensitivity as needed.

### 2. Upload the Firmware
1. Open the `.ino` sketch in the **Arduino IDE**.
2. Select **Board:** `Arduino Uno` and the corresponding USB **Port**.
3. Click **Upload** (only standard built-in libraries `SoftwareSerial.h` and `EEPROM.h` are required).

### 3. Pair & Connect via Android
1. Open your phone's **Settings → Bluetooth**, scan for **`HC-05`**, and pair using PIN **`1234`** (or **`0000`**). *(Note: Android lists SPP devices under "Saved" until a terminal app opens a socket.)*
2. Install and open **Serial Bluetooth Terminal** (by Kai Morich).
3. Go to **Menu (☰) → Devices → Bluetooth Classic**, select **`HC-05`**, and tap the **Connect** icon at the top right.
4. Once connected, the HC-05 LED slows from rapid flashing to a **double-blink every ~2 seconds**.

---

## Bluetooth Command Reference

All commands are case-insensitive and can be mapped to the macro buttons (`M1`–`M6`) in **Serial Bluetooth Terminal**.

| Command | Shortcut | Description |
| :--- | :---: | :--- |
| `TIME HH:MM:SS` | — | Syncs the software clock (e.g., `TIME 14:30:00`) |
| `ARM` | `A` | Starts a 10-second exit countdown, then arms the sensor |
| `DISARM` | `D` | Disarms the system and silences any active alarm |
| `SILENCE` | `S` | Mutes the active siren immediately while remaining armed |
| `STEALTH` | `M` | Toggles silent mode (phone alerts only, no piezo siren) |
| `WEEK` | `W` | Displays a 7-day bar chart of daily trigger totals |
| `HOURLY` | `B` | Displays today's 24-hour trigger breakdown |
| `DAY 0..6` | — | Displays the 24-hour breakdown for `N` days ago (`DAY 0` = today) |
| `LOGS` | `L` | Lists the most recent 30 event timestamps from EEPROM |
| `NEXTDAY` | — | Manually advances the day slot to test midnight rollover |
| `CLEAR` | `C` | Wipes all 7-day metrics and event logs from EEPROM |
| `STATUS` | `?` | Shows clock sync status, alarm state, stealth mode, and ring buffer usage |
| `HELP` | `H` | Prints the command list to the terminal |

---

## EEPROM Memory Map (`1,024 Bytes`)

| Address Range | Size | Purpose |
| :--- | :---: | :--- |
| `0x000 – 0x00F` | 16 B | Magic header (`0xB4`), active day slot (`0..6`), and day epoch |
| `0x010 – 0x0B7` | 168 B | `7 days × 24 hours` matrix (`uint8_t` per hour, max 255 triggers/hr) |
| `0x0C8 – 0x383` | 700 B | 350-slot wear-leveled circular log buffer (`2 bytes` per bit-packed entry) |
| `0x384 – 0x3FF` | 124 B | Reserved / unused |

Each 16-bit log entry packs four fields:
```text
[ 15..14: Gen Tag (2b) | 13..11: Day Slot (3b) | 10..6: Hour (5b) | 5..0: Minute (6b) ]
```

---

## License

MIT License — feel free to modify, extend, and share.
