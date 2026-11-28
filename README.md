# Xiaomi 1S dashboard → generic scooter controller (ESP32-C3 bridge)

Keep the **original Xiaomi Mi Scooter 1S dashboard** and drive a **cheap, non-Xiaomi motor controller** with it.

An ESP32-C3 sits between the two. It pretends to be the Xiaomi motor controller towards the dashboard, reads the throttle and brake values the dashboard sends, and turns the throttle into a PWM signal for the real controller. It also measures wheel speed from the controller's speed (YBS) signal and reports it back to the dashboard so the speedometer works.

> **Status: work in progress.** The firmware is still in development, assembled in a test setup, and is **not a final version**. Battery level is not implemented (it is not yet decided whether it will be added). Photos will be added later. Read "Known limitations" before putting this on a scooter you ride.

## How it works

```
                 1-wire UART, 115200 8N1
  [Xiaomi 1S  ] <------------------------> [ ESP32-C3 ] --PWM--> [ throttle input of ]
  [ dashboard ]   55 AA ... packets          |        |           [ generic controller ]
       |                                     |        |
   throttle + brake                          |        +<-- YBS speed pulses (divider + cap)
   (inside packets)                          +<-- light button
```

1. The dashboard polls its "controller" with `55 AA` packets (command `0x20`). The throttle and brake values are inside these packets (bytes 7 and 8 in this firmware).
2. The firmware validates the checksum, scales throttle to 0–255 and outputs PWM on the throttle pin. If the brake is above the threshold, throttle output is 0.
3. The firmware answers the dashboard with a `55 AA` reply packet carrying speed and headlight state.
4. Speed comes from controller speed pulses (15 pulses per wheel revolution, 8.5" wheel in the default config), filtered and smoothed.

## Hardware

| Part | Notes |
|---|---|
| ESP32-C3 board | ESP32-C3 Super Mini |
| Xiaomi Mi Scooter 1S dashboard | Original unit |
| Generic motor controller | [TODO: model] — must accept an analog throttle (typically about 0.8–4.2 V) |
| Resistor divider 10 kΩ / 20 kΩ + 10–100 nF capacitor | For the speed pulse input (5 V → 3.3 V, plus noise filtering) |
| PWM output filter | None in this build: the PWM goes straight to the controller's throttle input. If your controller expects a smooth analog voltage, add an RC filter. |
| 5 V supply filtering | The buck converter powering the ESP32 has a filter on its 5 V output |

### Pins (see top of the sketch)

| Function | GPIO |
|---|---|
| Dashboard UART RX | 20 |
| Dashboard UART TX | 21 |
| Throttle PWM out | 4 |
| Headlight button (to GND, internal pull-up) | 3 |
| Speed pulse in (YBS) | 6 |

### Dashboard wiring

Xiaomi M365-family dashboards typically use 4 wires: 5 V, GND, a half-duplex data line, and a power button line. Other projects use red = 5 V, black = GND, yellow = data, green = button, but **verify this on your own unit with a multimeter**.

The single half-duplex data line goes directly to ESP32 RX (GPIO 20). ESP32 TX (GPIO 21) is connected to the same line through a 1 kΩ resistor. Because RX sees the line directly, the ESP32 also receives its own transmitted bytes (echo), which the firmware discards after sending.

[TODO: add a photo or schematic showing exactly where the resistor sits.]

### Controller wiring

The ESP32 is powered from a buck converter (5 V, with a filter on its output).

[TODO: throttle input, speed signal output and ground reference of the controller.]

## Build and flash

- Arduino IDE or PlatformIO, ESP32 Arduino core (**3.x recommended**).
- Board: ESP32C3 Dev Module (works for the ESP32-C3 Super Mini). Open the sketch and flash.
- Super Mini note: if the serial monitor stays silent, enable "USB CDC On Boot" in the Arduino IDE board settings.
- The sketch calls `Serial1.begin(115200, SERIAL_8N1, DASH_RX_PIN, DASH_TX_PIN)`.

## Configuration

Constants at the top of the sketch:

- `THROTTLE_MIN` / `THROTTLE_MAX`: raw throttle range reported by the dashboard (42–203 in this build)
- `BRAKE_THRESHOLD`: raw brake value above which throttle is cut
- `PULSES_PER_REV`, `WHEEL_DIAMETER_M`: speed calibration
- `MIN_VALID_PERIOD_US`, `MAX_VALID_PERIOD_US`: speed pulse filter (see limitations)

## Known limitations (please read)

- **No throttle timeout in the current code.** If the dashboard stops sending packets, PWM stays at its last value. Add a watchdog that sets PWM to 0 after about 250 ms without a valid throttle packet before riding.
- **Speed readout tops out at about 36 km/h** because pulses with a period under 4.5 ms are treated as PWM interference. Change `MIN_VALID_PERIOD_US` if your scooter is faster.
- **PWM noise can leak into the speed signal.** The filter and the RC network on the speed input help, but a higher PWM frequency or an external DAC would be a cleaner fix.
- **Packet types are not strictly checked.** Any valid `0x20` packet is read as throttle/brake. Confirm packet types on your dashboard with a logic analyzer.
- **Reply packet bytes are hard-coded** and were captured from one specific 1S dashboard. Other dashboard firmware versions may expect different content.
- The firmware blocks briefly in `sendPacket()` while it discards the echo on the shared line. If your line has no echo, remove that part.
- Throttle control is safety-critical. **Test with the rear wheel off the ground first**, keep a hand on the brake, and use at your own risk.

## Related projects

- OpenSourceEBike, ESP32 board between the original dashboard and a VESC: https://opensourceebike.github.io/build_EScooter_Xiaomi_M365/build_EScooter_board/build_EScooter_board.html
- lucidnx/Scooter_Dashboard_Support, M365/1S/Pro 2 dashboards on VESC: https://github.com/lucidnx/Scooter_Dashboard_Support
- m365fw/vesc_m365_dash, original dashboard on VESC: https://github.com/m365fw/vesc_m365_dash
- SmartESC_STM32_v3, open firmware for the Xiaomi ESC that works with the stock dashboard: https://github.com/Koxx3/SmartESC_STM32_v3
- Xiaomi M365 packet protocol notes: https://github.com/etransport/ninebot-docs/wiki/protocol

## License

[TODO: choose a license, for example MIT or GPL-3.0]

## Disclaimer

Not affiliated with Xiaomi. Modifying a scooter's drive electronics can make it unsafe or illegal to ride on public roads in your country. You are responsible for what you build and ride.
