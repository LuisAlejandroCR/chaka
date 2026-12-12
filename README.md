<!-- README.md: portada de chaka para el jurado y para quien quiera replicarlo: problema, estado por pieza,
     dónde está QNX, cómo correrlo, cableado, límites y uso de IA. Es el único Markdown de entrada del repo.
     Solo describe lo que corre; lo demás va como "Pending" en la tabla de estado. Los GPIO salen de
     firmware/include/pins.h (la fuente) y los comandos de los scripts de tools/. -->

<p align="center"><i>Demo animation and video: pending. Both will show the real boards.</i></p>

<h1 align="center">chaka</h1>

<p align="center">
  <b>Real hardware for QNX 8.0 in QEMU, without a Raspberry Pi.</b><br>
  Two ESP32-S3 boards and a CAN bus on your desk; the decision is made by a QNX process on your laptop.<br>
  <i>Chaka</i> is Quechua for "bridge".
</p>

<p align="center">
  <img src="https://img.shields.io/badge/QNX-8.0-1f6feb" alt="QNX 8.0">
  <img src="https://img.shields.io/badge/target-QEMU%20x86__64-5b3a8c" alt="Target: QEMU x86_64">
  <img src="https://img.shields.io/badge/boards-2x%20ESP32--S3-e7352c" alt="Boards: two ESP32-S3">
  <img src="https://img.shields.io/badge/tests-24%20host%20%C2%B7%2016%20checks%20in%20QNX-2ea44f" alt="Tests: 24 on the host, 16 checks in QNX">
  <img src="https://img.shields.io/badge/video-pending-lightgrey" alt="Video: pending">
</p>

<p align="center"><b>
  <a href="#status">Status</a> · <a href="#where-qnx-is">Where QNX is</a> · <a href="#run-it">Run it</a> ·
  <a href="#hardware">Hardware</a> · <a href="#limits">Limits</a> · <a href="#ai-use">AI use</a>
</b></p>

---

## The problem

QNX 8.0 is free for non-commercial use and runs in QEMU, so anyone with a laptop can start. But a virtual machine has
no pins: there is nothing to wire a sensor or a CAN bus to. QNX's
[quick start guides](https://www.qnx.com/developers/docs/qnxeverywhere/com.qnx.doc.target_images/topic/qsti_qemu/getting_started.html)
cover QEMU and the Raspberry Pi 4 and 5, and only the second one has them. Without that board, an embedded system ends
up being tested against made-up data.

chaka brings the wires in. One ESP32-S3 lives on a CAN bus and carries its frames over Wi-Fi to a QNX process in
QEMU. QNX decides, and the answer comes back to a box with a screen.

```mermaid
flowchart LR
  SIM["<b>bms_sim</b><br/>ESP32-S3<br/>simulated device"] <-->|"CAN, 125 kbit/s<br/>2x SN65HVD230"| GW["<b>gateway</b> (the box)<br/>ESP32-S3, 2.8in screen,<br/>speaker, button"]
  GW <-->|"Wi-Fi, UDP<br/>chaka-udp v1"| G["<b>guard</b><br/>QNX 8.0 in QEMU<br/>decides"]
```

The box never guesses. When it has no fresh decision from QNX it shows `UNSURE`, not the last known answer.

## Status

Work in progress. Every command in this table was last run on 2026-12-12.

| Piece | State | Where, and how to check it |
|---|---|---|
| QNX 8.0 guest in QEMU, inside WSL2 | Runs | `tools/qemu/boot_qnx.sh` |
| Network link out of the QNX guest | Runs: 5 of 5 lines echoed by the WSL2 host | `qnx/echo_client/`, `tools/qemu/run_echo_test.sh` |
| First guard on QNX: battery charging | Runs: 16 of 16 checks pass against **simulated** boards | `qnx/charge_guard/`, `tools/qemu/run_guard_test.sh` |
| Firmware of the two boards | Builds; its core passes 12 of 12 host tests | `firmware/`, `pio run`, `pio test -e native` |
| The two boards on one CAN bus, and the box talking to QNX over Wi-Fi | **Pending**: not tested yet | — |
| Bridge as a QNX resource manager, so any QNX program can read and write CAN frames under `/dev/chaka/` | **Pending** | — |
| Demo guard: hands control back to the driver when the sensors of a simulated autopilot contradict each other | **Pending** | — |
| Distance sensors: laser and ultrasonic | **Pending** | [Parts](#parts) |
| Small car with motors, which moves only with a fresh go-ahead from QNX and stops on any other answer, or on none | **Pending**: not built yet | [Parts](#parts) |
| Animation and video | **Pending** | `docs/media/` |

## Where QNX is

The guard is one QNX process. It opens the UDP path from inside QEMU, so nothing has to be forwarded into the guest.

| QNX API | File and function | What it does |
|---|---|---|
| `timer_create()` with a pulse | [`main.c`](qnx/charge_guard/main.c): `attach_timer()`, `arm_bms_deadline()`, `on_bms_deadline()` | Every status frame pushes a one-shot deadline back; if it expires, its pulse blocks the charge |
| `resmgr_attach()` | [`main.c`](qnx/charge_guard/main.c): `attach_device()`, `on_open()`, `on_read()` | `cat /dev/chaka` tells the decision and the reason; opening it to write is refused |
| `select_attach()` | [`main.c`](qnx/charge_guard/main.c): `on_socket()` | The UDP socket joins the same dispatch loop: one thread, no polling |
| None, on purpose | [`guard_policy.c`](qnx/charge_guard/guard_policy.c): `guard_decide()` | The rule itself, in plain C, so it can also be tested on a PC |
| Sockets from the guest | [`echo_client.c`](qnx/echo_client/echo_client.c): `main()` | The link test: checks every echoed byte |

**Why an RTOS.** "The other side went silent" is a deadline, not a message. One QNX process owns that deadline, and
if the process dies the box stops hearing decisions and shows `UNSURE`.

**The rule it runs today.** No fresh, accepted answer from the battery, no charging. India's AIS-156 (Amendment 3,
cl. 6.1.3 f) asks the charger to communicate with the battery management system, and China's GB 43854-2024
(cl. 5.2.5) asks for mutual recognition before charging. Neither one mandates CAN; here CAN is one possible transport.

## Run it

| | |
|---|---|
| QNX version | 8.0.0 (SDP 8.0, with the free [QNX Everywhere](https://www.qnx.com/products/everywhere/) non-commercial license) |
| Target | QEMU x86_64 8.2 inside WSL2 (Ubuntu 24.04); KVM is not needed |
| Toolchain | `qcc -Vgcc_ntox86_64` |

### 1. Prepare QNX, once

Install SDP 8.0 in `~/qnx800` inside WSL2; QNX explains it in
[Using QNX SDP with WSL2](https://qnx.software/en/blog/2026/using-qnx-sdp-with-wsl2-on-windows). Then build the image
in `~/qnx-work/vm`, which is where the scripts look for it:

```bash
sudo apt install -y qemu-system-x86 make g++ python3
[ -f ~/.ssh/id_ed25519 ] || ssh-keygen -t ed25519 -N "" -f ~/.ssh/id_ed25519
source ~/qnx800/qnxsdp-env.sh
mkdir -p ~/qnx-work/vm && cd ~/qnx-work/vm
mkqnximage --type=qemu --arch=x86_64 --graphics=no --ssh-ident=$HOME/.ssh/id_ed25519.pub --build
```

Without KVM, `sshd` crashes inside the guest. [`tools/qemu/image_snippets.md`](tools/qemu/image_snippets.md) has the
three lines that fix it; add them and build the image again.

### 2. Try it with no boards

Inside WSL2, from the root of this repository:

```bash
make -C qnx/charge_guard test        # the rule and the bytes, on the PC: 12 tests
bash tools/qemu/run_guard_test.sh    # builds with qcc, boots QNX, runs every case, stops QEMU
```

The second command ends with `run_guard_test: ALL PASSED`. The link test on its own:

```bash
source ~/qnx800/qnxsdp-env.sh
qcc -Vgcc_ntox86_64 -Wall -Wextra -o qnx/echo_client/echo_client qnx/echo_client/echo_client.c -lsocket
bash tools/qemu/run_echo_test.sh     # ends with 5/5 lines echoed
```

### 3. Flash the boards

Needs [PlatformIO](https://platformio.org/). Use the UART USB port of each board: the serial log comes out there.

```bash
cd firmware
cp src/gateway/secrets.h.example src/gateway/secrets.h   # fill in your Wi-Fi by hand; git-ignored
pio run                                                  # builds both images
pio run -e bms_sim -t upload -t monitor --upload-port <PORT_B>
pio run -e gateway -t upload -t monitor --upload-port <PORT_A>
pio test -e native                                       # host tests; needs g++ (Linux, macOS or WSL2)
```

`CHAKA_CAN_MODE` in `platformio.ini` picks the bus, and **both boards must use the same value**:

| Value | Bus |
|---|---|
| `0` | Two boards with transceivers |
| `1` | One open-drain wire with a 4.7 kΩ pull-up; bench only, unproven |
| `2` | Self-test: one board alone, no wires. Two boards in this mode do not talk to each other |

### 4. Join the boards and QNX

Not tested yet with the real boards. From a PC on the same network, with the IP the box shows, a stand-in for the
guard checks the boards first (Python 3, standard library only):

```bash
python tools/host/fake_guard.py <box-ip>
```

Then the real guard, inside WSL2, after step 2 has built it:

```bash
bash tools/qemu/boot_qnx.sh
scp -O -P 2222 qnx/charge_guard/build/charge_guard root@127.0.0.1:/tmp/
ssh -p 2222 root@127.0.0.1 /tmp/charge_guard <box-ip>      # leave it running
ssh -p 2222 root@127.0.0.1 cat /dev/chaka                  # from another terminal
ssh -p 2222 root@127.0.0.1 slay charge_guard               # the box should turn yellow
kill "$(cat ~/qnx-work/vm/output/qemu.pid)"                # stop QEMU
```

## Hardware

Two ESP32-S3 DevKitC-1 N16R8 and one SN65HVD230 CAN transceiver module (3.3 V) per board. The box also has a
2.8" ILI9341 SPI screen, a MAX98357A amplifier with a speaker, and a push button. `bms_sim` has one push button.

| Function | Board | GPIO |
|---|---|---|
| CAN TX → transceiver CTX | both | 18 |
| CAN RX ← transceiver CRX | both | 8 |
| Silence the simulated device: each press toggles it | `bms_sim` | 0 (BOOT) |
| Over-temperature fault: each press toggles it, button to GND | `bms_sim` | 7 |
| RGB LED (some boards need the "RGB" solder pad bridged) | `bms_sim` | 48 |
| Say the current state, button to GND | `gateway` | 7 |
| Amplifier BCLK / LRC / DIN | `gateway` | 15 / 16 / 17 |
| Screen SCLK / MOSI / MISO / CS / DC / RST | `gateway` | 12 / 11 / 13 / 10 / 9 / 21 |

Wire CANH to CANH, CANL to CANL, and a common ground between the two boards. Each end needs 120 Ω, which most
modules already have: with the power off, CANH to CANL should read about 60 Ω.

### What the box shows

| Screen | Tone | Meaning |
|---|---|---|
| Green `CHARGE` | rising | The battery is fresh, has no faults and accepted the last request |
| Red `BLOCK` | low | The battery is silent, has a fault, rejected the request, did not answer it, or is full |
| Yellow `UNSURE` | single mid | No fresh decision |
| Yellow `UNSURE`, QNX link crossed out | falling | The link to the guard was up and dropped |

A tone plays once the new state holds for 300 ms; power-on is silent. The box button says the current state aloud.

### Parts

| Part | Quantity | For | State |
|---|---|---|---|
| ESP32-S3 DevKitC-1 N16R8 | 2 | The two nodes | In use |
| SN65HVD230 CAN module, 3.3 V | 2 | One per board | On hand; the bus between the boards is not tested yet |
| 2.8" ILI9341 SPI screen, MAX98357A amplifier, speaker, push button | 1 each | The box | In use |
| Two-wheel-drive chassis with 2 motors and a 4x AAA holder | 1 | The car | **Pending**, COP 37,300 |
| L298N motor driver | 1 | The car | **Pending**, COP 9,900 |
| US-100 ultrasonic distance sensor | 1 | The car | **Pending**, COP 14,900 |
| VL53L0X laser distance sensor; it measures a single point | 1 | The car | **Pending**, COP 17,900 |

Prices are from one store in Bogotá, checked on 2026-12-12: COP 80,000 for the car, without shipping, the 4 AAA cells
or the USB battery that powers its board. The pins of the sensors and motors will be listed once they are tested.

## Where things are

| Path | What |
|---|---|
| `qnx/charge_guard/` | The guard: `main.c` (QNX), `guard_policy.c` (the rule), `guard_wire.c` (the bytes) and its host tests |
| `qnx/echo_client/` | QNX client for the link test |
| `firmware/src/gateway/`, `firmware/src/bms_sim/` | The two nodes |
| `firmware/include/pins.h` | Every GPIO and panel constant |
| `firmware/lib/chaka_core/` | UDP wire format (`chaka_wire.h`), demo CAN frames (`demo_frames.h`) and announced state (`announce.h`); no Arduino |
| `firmware/echo_server/` | ESP32-S3 echo server for the link test against a board |
| `tools/qemu/` | Boot QNX in QEMU and run the tests there |
| `tools/host/` | PC stand-ins: `fake_gateway.py` for the two boards, `fake_guard.py` for the QNX guard |
| `tools/voice/make_voice.ps1` | Regenerates the spoken states (`voice_clips.h`) with the offline Windows voice |

<details>
<summary>Serial commands (115200 baud)</summary>

| Board | Commands |
|---|---|
| `gateway` | `dump`, `ip`, `demo 0-4`, `say`, `cue 0-3`, `mute 0\|1` (tones only), `rot 0-7`, `inv 0\|1`, `bgr 0\|1` |
| `bms_sim` | `mute`, `talk`, `fault ot\|ov\|cell`, `clear`, `soc <0-100>`, `led <gpio>` |

</details>

## Limits

- It is for learning and testing. QEMU and Wi-Fi give no real-time guarantees, and no timing figures are published.
- A bench prototype with a simulated battery: not certified, and no claim of compliance with any standard.
- The CAN frames are our own demo layout, not a vendor or standard protocol.

## AI use

- **Claude Code** was used for research, code, tests and documentation in every folder of this repository.
  **Gemini** produced the first design of the box's screen.
- There is no AI model in the decision, on purpose: the rule has to be small enough to read.
- The author chose the problem, the scope and the limits, and answers for the result.

**Prior work.** The display wiring and panel settings (`firmware/include/lgfx_panel.h` and the display pins in
`pins.h`) come from an earlier personal project. The rest was started for this hackathon in December 2026.

## Team

Built by [@LuisAlejandroCR](https://github.com/LuisAlejandroCR) for the [QNX Global Hackathon](https://qnx.devpost.com/).

## License

Pending. An open-source license will be added before this repository is made public.
