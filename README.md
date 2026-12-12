<!-- README.md: portada de chaka para el jurado y para quien quiera replicarlo — qué es, qué corre hoy,
     cableado, compilación y pruebas. Los GPIO salen de firmware/include/pins.h (la fuente); aquí solo se resumen.
     Solo describe lo que ya existe en el repo. Lo aprendido y los errores pagados van en LEARNINGS.md;
     los textos de Devpost viven fuera de este repo. -->
# chaka

**No handshake, no charge.** A real CAN bus from a battery to **QNX 8.0 running in QEMU**, with two ESP32-S3
boards and no Raspberry Pi.

*Chaka* is Quechua for "bridge".

```mermaid
flowchart LR
  BMS["<b>bms_sim</b><br/>ESP32-S3<br/>simulated battery"] <-->|"CAN, 125 kbit/s<br/>2x SN65HVD230"| GW["<b>gateway</b><br/>ESP32-S3 + 2.8in screen<br/>+ speaker + button"]
  GW <-->|"Wi-Fi, UDP<br/>chaka-udp v1"| G["<b>charge guard</b><br/>QNX 8.0 in QEMU<br/>decides: allow or block"]
```

## The problem

A charger should not push current into a lithium battery that cannot answer. India's AIS-156 (Amendment 3,
cl. 6.1.3 f) requires the charger to communicate with the battery management system (BMS), and China's
GB 43854-2024 (cl. 5.2.5) requires mutual recognition before charging. Neither one mandates CAN; here CAN is one
possible transport.

chaka puts that rule on a bench you can touch: **no fresh communication and acknowledgment from the BMS, no
charging.** The box never guesses. Without a fresh decision it shows `UNSURE`, not green.

## Status

Work in progress, last checked 2026-12-12.

| Piece | Where | State |
|---|---|---|
| `bms_sim` and `gateway` firmware | `firmware/` | Both build; the shared core passes 12 of 12 host tests |
| Two boards on one CAN bus | `firmware/` | Not tested yet |
| QNX 8.0 guest in QEMU (WSL2) | `tools/qemu/` | Boots and runs a `qcc` binary over SSH |
| QNX outbound link | `qnx/echo_client/` | 5 of 5 lines echoed against the WSL2 host; not tested against a board yet |
| Charge guard on QNX | `qnx/charge_guard/` | Runs on QNX 8.0 in QEMU and passes every allow and block case against **simulated** boards (`tools/host/fake_gateway.py`); not tested against the real ones yet |

## What the box shows

| Screen | Tone | Meaning |
|---|---|---|
| Green `CHARGE` | rising | The BMS is fresh, has no faults and accepted the last request |
| Red `BLOCK` | low | The BMS is silent, has a fault, rejected the request, did not answer it, or is full |
| Yellow `UNSURE` | single mid | No fresh decision |
| Yellow `UNSURE`, QNX link crossed out | falling | The link to the guard was up and dropped |

A tone plays once the new state holds for 300 ms; power-on is silent. The box button says the current state aloud.
The gateway decides nothing: it carries frames and shows the decision it receives.

## Hardware

Two ESP32-S3 DevKitC-1 N16R8 and one SN65HVD230 CAN transceiver module (3.3 V) per board. The gateway also has a
2.8" ILI9341 SPI screen, a MAX98357A amplifier with a speaker, and a push button. `bms_sim` has one push button.

| Function | Board | GPIO |
|---|---|---|
| CAN TX → transceiver CTX | both | 18 |
| CAN RX ← transceiver CRX | both | 8 |
| Silence the BMS: each press toggles it | `bms_sim` | 0 (BOOT) |
| Over-temperature fault: each press toggles it, button to GND | `bms_sim` | 7 |
| RGB LED (some boards need the "RGB" solder pad bridged) | `bms_sim` | 48 |
| Say the current state, button to GND | `gateway` | 7 |
| Amplifier BCLK / LRC / DIN | `gateway` | 15 / 16 / 17 |
| Screen SCLK / MOSI / MISO / CS / DC / RST | `gateway` | 12 / 11 / 13 / 10 / 9 / 21 |

Wire CANH to CANH, CANL to CANL, and a common ground between the two boards. Each end needs 120 Ω, which most
modules already have: with the power off, CANH to CANL should read about 60 Ω.

## Build and run

### 1. Firmware

Needs [PlatformIO](https://platformio.org/). Use the UART USB port of each board: the serial log comes out there.

```bash
cd firmware
cp src/gateway/secrets.h.example src/gateway/secrets.h   # fill in your Wi-Fi by hand; git-ignored
pio run -e bms_sim -t upload -t monitor --upload-port <PORT_B>
pio run -e gateway -t upload -t monitor --upload-port <PORT_A>
pio test -e native                                       # host tests, needs g++
```

`CHAKA_CAN_MODE` in `platformio.ini` picks the bus, and **both boards must use the same value**:

| Value | Bus |
|---|---|
| `0` | Two boards with transceivers |
| `1` | One open-drain wire with a 4.7 kΩ pull-up; bench only, unproven |
| `2` | Self-test: one board alone, no wires. Two boards in this mode do not talk to each other |

### 2. Stand-in guard (PC)

From a PC on the same network, with the IP the box shows (Python 3, standard library only):

```bash
python tools/host/fake_guard.py <gateway-ip>
```

What should happen: the box turns green. Press BOOT on `bms_sim` and it turns red; press again and it goes back to
green. Stop the script and it turns yellow.

### 3. QNX 8.0 in QEMU

| | |
|---|---|
| QNX version | 8.0.0 (SDP 8.0, free non-commercial license from QNX Everywhere) |
| Target | QEMU x86_64 inside WSL2 (Ubuntu 24.04), no KVM needed |
| Toolchain | `qcc -Vgcc_ntox86_64` |

The scripts expect the SDP in `~/qnx800` and the image in `~/qnx-work/vm`.
[`tools/qemu/image_snippets.md`](tools/qemu/image_snippets.md) has the image build and the `sshd` fix for QEMU
without KVM. Then, inside WSL2, from the root of this repository:

```bash
source ~/qnx800/qnxsdp-env.sh
qcc -Vgcc_ntox86_64 -Wall -Wextra -o qnx/echo_client/echo_client qnx/echo_client/echo_client.c -lsocket
bash tools/qemu/run_echo_test.sh                  # self-test against the WSL2 host: 5/5 lines echoed
bash tools/qemu/run_echo_test.sh <board-ip> 7000  # against a board running firmware/echo_server
```

### 4. The charge guard on QNX

One QNX process decides. It is a client of the gateway, so nothing is forwarded into the guest.

| QNX piece | Where | What it does |
|---|---|---|
| `timer_create()` + pulse | `attach_timer()`, `arm_bms_deadline()` and `on_bms_deadline()` in `main.c` | Every battery status pushes a one-shot deadline back; when it expires, its pulse blocks the charge |
| `resmgr_attach()` | `attach_device()` and `on_read()` in `main.c` | `cat /dev/chaka` tells the decision and the reason; opening it to write is refused |
| `select_attach()` | `on_socket()` in `main.c` | The UDP socket arrives through the same dispatch loop: one thread, no polling |
| The rule, no QNX API | `guard_decide()` in `guard_policy.c` | Allow or block, and why |

No boards needed, inside WSL2 from the root of this repository:

```bash
make -C qnx/charge_guard test        # the rule and the bytes, on the PC; compared with the firmware's own encoder
bash tools/qemu/run_guard_test.sh    # builds with qcc, boots QNX, runs every case, stops QEMU
```

Against the real box, with the IP its screen shows:

```bash
bash tools/qemu/boot_qnx.sh
scp -O -P 2222 qnx/charge_guard/build/charge_guard root@127.0.0.1:/tmp/
ssh -p 2222 root@127.0.0.1 /tmp/charge_guard <box-ip>      # leave it running
ssh -p 2222 root@127.0.0.1 cat /dev/chaka                  # from another terminal
ssh -p 2222 root@127.0.0.1 slay charge_guard               # the box should turn yellow
kill "$(cat ~/qnx-work/vm/output/qemu.pid)"                # stop QEMU
```

## Where things are

| Path | What |
|---|---|
| `firmware/include/pins.h` | Every GPIO and panel constant |
| `firmware/lib/chaka_core/` | UDP wire format (`chaka_wire.h`), demo CAN frames (`demo_frames.h`) and announced state (`announce.h`); no Arduino |
| `firmware/src/gateway/`, `firmware/src/bms_sim/` | The two nodes |
| `firmware/echo_server/` | ESP32-S3 echo server for the QNX link test |
| `qnx/charge_guard/` | The charge guard: `main.c` (QNX), `guard_policy.c` (the rule), `guard_wire.c` (the bytes) and its host tests |
| `qnx/echo_client/` | QNX client for the link test |
| `tools/qemu/` | Boot QNX in QEMU and run the link test and the guard test |
| `tools/host/fake_guard.py` | PC stand-in for the QNX guard, for bring-up only |
| `tools/host/fake_gateway.py` | PC stand-in for the two boards, to test the QNX guard without hardware |
| `tools/voice/make_voice.ps1` | Regenerates the spoken states (`voice_clips.h`) with the offline Windows voice |

<details>
<summary>Serial commands (115200 baud)</summary>

| Board | Commands |
|---|---|
| `gateway` | `dump`, `ip`, `demo 0-4`, `say`, `cue 0-3`, `mute 0\|1` (tones only), `rot 0-7`, `inv 0\|1`, `bgr 0\|1` |
| `bms_sim` | `mute`, `talk`, `fault ot\|ov\|cell`, `clear`, `soc <0-100>`, `led <gpio>` |

</details>

## Limits

- A bench prototype with a simulated battery. It is not certified and does not claim compliance with any standard.
- The CAN frames are our own demo layout, not a vendor or standard BMS protocol.
- No timing or latency figures are published.
