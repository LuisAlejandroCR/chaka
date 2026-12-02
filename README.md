<!-- README.md: portada pública de chaka — qué es, cableado de las dos placas, cómo compilar y correr.
     Los números de GPIO salen de firmware/include/pins.h (la fuente); este archivo solo los resume.
     Lo aprendido y los errores pagados van en LEARNINGS.md, no aquí. -->
# chaka

*Chaka* is Quechua for "bridge". A physical CAN bus brought into **QNX 8.0 running in QEMU** on a Windows PC,
with two ESP32-S3 boards and no Raspberry Pi.

- `bms_sim` (ESP32-S3) plays a battery management system on the bus.
- `gateway` (ESP32-S3 + 2.8" screen) bridges the bus to QNX over Wi-Fi/UDP and shows what QNX decided.
- QNX runs the charge guard: **no fresh communication and acknowledgment from the BMS, no charging.**

**Status: work in progress.** Today this repository holds the ESP32 firmware and a PC stand-in for the guard.
The QNX side is not here yet, and nothing has run on the boards yet. The CAN frames are a demo layout of our
own, not a standard. No timing or latency figures are published.

## Layout

| Path | What |
|---|---|
| `firmware/` | PlatformIO project: `gateway`, `bms_sim`, and host tests of `lib/chaka_core` |
| `firmware/include/pins.h` | Every GPIO and panel constant |
| `firmware/lib/chaka_core/` | UDP wire format (`wire.h`) and demo CAN frames (`demo_frames.h`), no Arduino |
| `tools/host/fake_guard.py` | PC stand-in for the QNX guard, for bring-up only (Python 3, standard library) |
| `tools/voice/make_voice.ps1` | Regenerates `firmware/src/gateway/voice_clips.h`, the spoken states (offline Windows voice) |

## Hardware

Two ESP32-S3 DevKitC-1 N16R8, one SN65HVD230 CAN transceiver module per board (3.3 V).

| Function | GPIO |
|---|---|
| CAN TX → transceiver CTX | 18 |
| CAN RX ← transceiver CRX | 8 |
| BMS silence button (`bms_sim`) | 0 (BOOT) |
| BMS fault button to GND (`bms_sim`): each press toggles an over-temp fault | 7 |
| Box button to GND (`gateway`): say the current state aloud | 7 |
| Speaker amp MAX98357A BCLK / LRC / DIN (`gateway`, I2S1) | 15 / 16 / 17 |
| TFT SCLK / MOSI / MISO / CS / DC / RST (`gateway`) | 12 / 11 / 13 / 10 / 9 / 21 |

CANH to CANH and CANL to CANL between the two transceivers, common ground, 120 Ω at each end (most modules
already have it: ~60 Ω between CANH and CANL with power off). Bus mode: build flag `CHAKA_CAN_MODE` in
`platformio.ini` — `0` transceivers (default), `1` single open-drain wire with a 4.7 kΩ pull-up (bench only,
unproven), `2` self-test on one board with no wires. Both boards must use the same mode.

## Build and run

```bash
cd firmware
cp src/gateway/secrets.h.example src/gateway/secrets.h   # then fill in Wi-Fi by hand; never committed
pio run -e bms_sim -t upload -t monitor    # bare board, UART port
pio run -e gateway -t upload -t monitor    # the box, native USB port
pio test -e native                         # host tests
```

Then, from a PC on the same network, using the IP shown on the box:

```bash
python tools/host/fake_guard.py <gateway-ip>
```

Expected: green `CHARGE ALLOWED`; press BOOT on `bms_sim` → red `CHARGE BLOCKED`; stop the script → yellow
`NO DECISION`. Each change of the shown state, once it holds 300 ms, plays a tone on the box: rising = CHARGE,
low = BLOCK, single mid = UNSURE, falling = QNX link lost. Power-on is silent.

Serial commands — `gateway`: `dump`, `ip`, `demo 0-4`, `say`, `cue 0-3`, `mute 0|1` (tones only), `rot 0-7`,
`inv 0|1`, `bgr 0|1`. `bms_sim`: `mute`, `talk`,
`fault ot|ov|cell`, `clear`, `soc <0-100>`.
