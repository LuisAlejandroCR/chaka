<!-- WIRING.md: how the two ESP32-S3 boards of chaka are wired to each other, in the three bus modes, and the
     bring-up order. Mirrors firmware/include/pins.h. Not the protocol (docs/PROTOCOL.md). -->

# Wiring

Two ESP32-S3 DevKitC-1 N16R8 boards:

| Node | Board | Uses | USB port for serial |
|---|---|---|---|
| `gateway` | The box (TFT 2.8" ILI9342 + mic + amp + button) | TFT and CAN. Mic, amp and button stay wired but unused | Native USB (`ARDUINO_USB_CDC_ON_BOOT=1`) |
| `bms_sim` | Bare board on a breadboard | CAN, BOOT button, on-board RGB LED | UART / COM (`ARDUINO_USB_CDC_ON_BOOT=0`) |

## Pins (both boards)

| Function | GPIO | Notes |
|---|---|---|
| CAN TX | 18 | Left header, free on the box |
| CAN RX | 8 | Left header, next to 18. Unused in open-drain and self-test modes |
| BMS silence button | 0 | The BOOT button of `bms_sim` |
| TFT SCLK / MOSI / MISO / CS / DC / RST | 12 / 11 / 13 / 10 / 9 / 21 | `gateway` only, as in an earlier project. Backlight tied to 3V3 |

The bus mode is the build flag `CHAKA_CAN_MODE` in `firmware/platformio.ini` (both envs must match).

## Mode 0 — transceivers (recommended, the default)

One SN65HVD230 module (3.3 V; not the 5 V TJA1050) per board.

```
ESP32 gateway          SN65HVD230 #1               SN65HVD230 #2          ESP32 bms_sim
GPIO18 (TX) ───────── CTX (D)                       CTX (D) ───────────── GPIO18 (TX)
GPIO8  (RX) ───────── CRX (R)                       CRX (R) ───────────── GPIO8  (RX)
3V3 ───────────────── 3V3      CANH ══ twisted ══ CANH      3V3 ────────── 3V3
GND ───────────────── GND      CANL ══  pair   ══ CANL      GND ────────── GND
                               (120 Ω on board)    (120 Ω on board)
GND gateway ─────────────────────── common ground ─────────────────────── GND bms_sim
```

- Most SN65HVD230 boards already carry a 120 Ω resistor between CANH and CANL: with two boards, that is the
  two terminations the bus needs. Measure CANH–CANL with power off: about 60 Ω is right. 120 Ω means one board
  has none; ~40 Ω means an extra one somewhere.
- If the module has an `Rs` pin, tie it to GND (high-speed mode).

## Mode 1 — open-drain single wire (no transceiver; bench only, unproven)

```
3V3 (one board only) ──[4.7 kΩ]──┬──────────── one wire ────────────┬
                                  GPIO18 gateway                     GPIO18 bms_sim
GND gateway ════════════════════════ common ground ════════════════ GND bms_sim
```

Each board drives the line only low, and reads the same line (wired-AND). Never cross TX and RX. Short
wires (< 30 cm), 125 kbit/s. Espressif does not document two boards this way: if it fails, go to mode 0.
Plan B if open-drain is not accepted: TX → Schottky diode (BAT43/BAT54, cathode at TX) → line, RX on the line.

## Mode 2 — self-test (one board, no wires)

Each board alone sends and receives its own frames. Proves the driver and the firmware, not a bus.

## Bring-up order

Stop at the first step that fails. Flashing is always manual and never during a recording.

1. Back up the box flash first (`read_flash 0x0 0x1000000`, see the earlier project `hardware/PINOUT.md`).
2. `bms_sim` alone in mode 2: serial shows `stat READY ... tx N fail 0`.
3. `gateway` alone in mode 2: the screen shows `NO DECISION` and `BMS never heard`.
4. Mode 0, both boards wired, no Wi-Fi: the box shows `BMS READY SoC 42%`; `dump` on its serial prints `rx 110 [8] ...`.
   Press BOOT on `bms_sim`: the box shows `BMS SILENT n s` within half a second.
5. Wi-Fi: create `firmware/src/gateway/secrets.h` from the example (by hand). The top bar shows `IP:7100`.
6. From the PC on the same network: `python tools/host/fake_guard.py <IP>`. The box turns green
   (`CHARGE ALLOWED`, `BMS handshake ok`), the BMS LED turns green and its SoC climbs. Press BOOT: red,
   `CHARGE BLOCKED`, `BMS silent`. Stop the script: yellow, `NO DECISION`, `QNX link lost`.
7. Replace `fake_guard.py` with the QNX guard in QEMU (same messages).

## Panel tuning without reflashing

On the gateway serial: `rot 0..7`, `inv 0|1`, `bgr 0|1`. Write the chosen values into `pins.h` and here.
