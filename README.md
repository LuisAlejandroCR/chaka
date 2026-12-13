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
  <img src="https://img.shields.io/badge/tests-106%20host%20%C2%B7%20101%20checks%20in%20QNX-2ea44f" alt="Tests: 106 on the host, 101 checks in QNX">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-Apache--2.0-0f766e" alt="License: Apache-2.0"></a>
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

chaka brings the wires in. One ESP32-S3 lives on a CAN bus and carries its frames over Wi-Fi into QEMU, where the
**bridge** turns the bus into a path: `cat /dev/chaka/can` shows the frames, and writing a line sends one. Any QNX
program can use it, from the shell or from C.

The demo on top is a **takeover guard**: a QNX process that takes the car away from a simulated autopilot when the two
distance sensors contradict each other, something goes silent, or the driver steps in.

```mermaid
flowchart LR
  SIM["<b>test_bench</b><br/>ESP32-S3<br/>simulated car"] <-->|"CAN, 125 kbit/s<br/>2x SN65HVD230"| GW["<b>gateway</b> (the box)<br/>ESP32-S3, 2.8in screen,<br/>speaker, button"]
  subgraph QNX["QNX 8.0 in QEMU"]
    B["<b>bridge</b><br/>carries frames"] <-->|"/dev/chaka/can"| G["<b>takeover guard</b><br/>decides"]
  end
  GW <-->|"Wi-Fi, UDP<br/>chaka-udp v1"| B
```

The box never guesses. When it has no fresh decision from QNX it shows `DRIVER` and the cause, such as `No Wi-Fi` or `QNX lost`, not the
last known answer.

## Status

Work in progress. Every command in this table was last run on 2026-12-12.

| Piece | State | Where, and how to check it |
|---|---|---|
| QNX 8.0 guest in QEMU, inside WSL2 | Runs | `tools/qemu/boot_qnx.sh` |
| Network link out of the QNX guest | Runs: 5 of 5 lines echoed by the WSL2 host | `qnx/echo_client/`, `tools/qemu/run_echo_test.sh` |
| Bridge: the CAN bus as `/dev/chaka/can`, for any QNX program to read and write | Runs against a **simulated** gateway: 11 checks | `qnx/bridge/`, `tools/qemu/run_takeover_test.sh` (P1) |
| Takeover guard: one case per reason for `AUTO`, `STOP` and `DRIVER`, and the button that gives the car back | Runs against a **simulated** car: 60 checks | `qnx/takeover_guard/`, same script (P2) |
| One process dies and the other lives; the box falls back to `DRIVER` | Runs against a **simulated** box: 14 checks | Same script (P3) |
| The firmware of both boards, built for the PC, with QNX: the same cases plus resets and the motor rule | Runs with **typed distances and a simulated bus**: 82 checks | `firmware/host/`, `tools/host/rehearse.py --no-boards` |
| Second example: battery charge guard, without the bridge | Runs: 16 of 16 checks pass against **simulated** boards | `qnx/charge_guard/`, `tools/qemu/run_guard_test.sh` |
| Firmware of the boards: `gateway`, `test_bench` and `bms_sim` | Builds; the shared core passes 63 of 63 host tests | `firmware/`, `pio run`, `pio test -e native` |
| The two boards on one CAN bus, and the box talking to QNX over Wi-Fi | Ran on the real boards on 2026-12-12 with **typed distances**, no sensors: 48 of 48 cases, before the rule of the button. **Pending**: that rule has not run on the boards yet | `tools/host/rehearse.py` |
| Distance sensors: laser and ultrasonic | **Pending**: the code builds, the sensors have not arrived | `firmware/src/test_bench/sensors.cpp`, [Parts](#parts) |
| Small car that carries both boards and reaches QNX over Wi-Fi. It moves only with a fresh go-ahead and stops on any other answer, or on none | **Pending**: not built yet | [Parts](#parts) |
| Web page served by the PC: what the car sees, who is in charge, and a driver button for the phone | **Pending**: not started | — |
| Animation and video | **Pending** | `docs/media/` |

## Where QNX is

Two QNX processes. The bridge opens the UDP path from inside QEMU, so nothing has to be forwarded into the guest. The
guard is an ordinary client of it and knows nothing about UDP or the boards.

| QNX API | File and function | What it does |
|---|---|---|
| `resmgr_attach()` | [`bridge/main.c`](qnx/bridge/main.c): `attach_devices()`, `on_can_read()`, `on_can_write()` | The bus as `/dev/chaka/can`. Every open has its own place in the queue, so two readers see every frame. A bad line, or no gateway, refuses the write |
| Delayed `MsgReply()` and the unblock pulse | [`bridge/main.c`](qnx/bridge/main.c): `on_can_read()`, `wake_readers()`, `on_can_unblock()` | A read with no frames blocks without holding the bridge, and Ctrl-C still works on it |
| `iofunc_notify()` | [`bridge/main.c`](qnx/bridge/main.c): `on_can_notify()`, `wake_readers()` | `select()` and `ionotify()` work on the bus, so a client can wait for frames and timers at once |
| `select_attach()` on another process's path | [`takeover_guard/main.c`](qnx/takeover_guard/main.c): `find_bridge()`, `on_bridge()` | Frames reach the guard's only thread as events; if the bridge restarts, the guard finds it again |
| `timer_create()` with a pulse | [`takeover_guard/main.c`](qnx/takeover_guard/main.c): `attach_timer()`, `push_back()`, `on_deadline()` | One deadline for the car and one for the autopilot; every frame pushes its own back, and if it expires, its pulse takes the car away from the autopilot |
| `resmgr_attach()` | [`takeover_guard/main.c`](qnx/takeover_guard/main.c): `attach_decision()`, `on_open()`, `on_read()` | `cat /dev/chaka/decision` tells who drives and why; opening it to write is refused |
| None, on purpose | [`takeover_policy.c`](qnx/takeover_guard/takeover_policy.c): `takeover_decide()` | The rule itself, in plain C, so it can also be tested on a PC |

**Why an RTOS.** "The other side went silent" is a deadline, not a message. One QNX process owns that deadline. Bridge
and guard are separate processes: if the guard dies, the bridge keeps carrying frames and the box shows `DRIVER`; if
the bridge dies, the guard keeps running and says `DRIVER`.

**The rule.** The thresholds are in [`takeover_limits.h`](qnx/takeover_guard/takeover_limits.h): bench values, still to
be adjusted with measurements.

| Answer | When |
|---|---|
| `AUTO` | Car and autopilot talk, both sensors answer and agree, the autopilot is confident, the way is clear, all of it held for a while, and the driver handed the car over |
| `STOP` | Nothing has failed, and both sensors see an obstacle close; or they disagree, at any distance, for half a second in all at most |
| `DRIVER` | The driver took the control, the sensors disagree for longer, one is missing, the autopilot is unsure, or someone went silent; also while an obstacle has the car stopped |

**A person gives the car back.** Once the answer is `DRIVER`, for any reason, it stays `DRIVER` until the driver presses
the button of the car: a fault that fixes itself never brings `AUTO` back. It is the same when the guard starts, and a
restart of the car's board changes nothing. One press is enough, and it counts only once everything is fine: pressed
during the fault it does nothing, not even later, and the next press counts as the first. A press that gave the car back
is undone by another within a second; the button needs half a second of rest between two. `STOP` needs no button: the
obstacle goes away and `AUTO` returns.

**A link can fail in one direction only.** If the car hears nothing from QNX for 0.6 s, it stops its wheels and asks for
`DRIVER` by itself, because QNX may still hear the car and go on saying `AUTO`. From then on no `AUTO` moves the car
until QNX has said `DRIVER` and the driver presses the button.

### The second example: a battery charge guard

`qnx/charge_guard/` was the first guard of this project. It is one process that talks to the gateway directly. It runs
against simulated boards (`tools/qemu/run_guard_test.sh`); the box carries its frames, but no longer shows its state.

| QNX API | File and function | What it does |
|---|---|---|
| `timer_create()` with a pulse | [`main.c`](qnx/charge_guard/main.c): `attach_timer()`, `arm_bms_deadline()`, `on_bms_deadline()` | Every status frame pushes a one-shot deadline back; if it expires, its pulse blocks the charge |
| `resmgr_attach()` | [`main.c`](qnx/charge_guard/main.c): `attach_device()`, `on_open()`, `on_read()` | `cat /dev/chaka` tells the decision and the reason; opening it to write is refused |
| `select_attach()` | [`main.c`](qnx/charge_guard/main.c): `on_socket()` | The UDP socket joins the same dispatch loop: one thread, no polling |
| None, on purpose | [`guard_policy.c`](qnx/charge_guard/guard_policy.c): `guard_decide()` | The rule itself, in plain C, so it can also be tested on a PC |
| Sockets from the guest | [`echo_client.c`](qnx/echo_client/echo_client.c): `main()` | The link test: checks every echoed byte |

**Its rule.** No fresh, accepted answer from the battery, no charging. India's AIS-156 (Amendment 3,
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
make -C qnx/bridge test              # the text lines and the datagrams, on the PC
make -C qnx/takeover_guard test      # the rule and its frames, on the PC
bash tools/qemu/run_takeover_test.sh # host tests, qcc, boots QNX, every case, stops QEMU
```

The last command also runs the battery example and ends with `run_takeover_test: ALL PASSED`. To try the bus by hand,
start `python3 tools/host/fake_car.py` in one terminal (it plays both boards; its first lines list its commands) and
this in another:

```bash
bash tools/qemu/boot_qnx.sh
scp -O -P 2222 qnx/bridge/build/chaka_bridge qnx/takeover_guard/build/takeover_guard root@127.0.0.1:/tmp/
ssh -p 2222 root@127.0.0.1                                 # everything below runs inside QNX
/tmp/chaka_bridge 10.0.2.2 &                               # 10.0.2.2 is the PC; with the real box, its IP
cat /dev/chaka/status
cat /dev/chaka/can                                         # Ctrl-C to stop
echo 123#DEADBEEF > /dev/chaka/can                         # <id>#<bytes in hex>, as in cansend
/tmp/takeover_guard &
cat /dev/chaka/decision
```

Outside QNX, `kill "$(cat ~/qnx-work/vm/output/qemu.pid)"` stops it.

`python tools/host/rehearse.py --no-boards` goes one step further: it builds the real firmware of both boards for the PC
and runs every case with it, from Windows or from Linux.

The link test on its own:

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
pio run                                                  # builds every image
pio run -e test_bench -t upload -t monitor --upload-port <PORT_B>
pio run -e gateway -t upload -t monitor --upload-port <PORT_A>
pio test -e native                                       # host tests; needs g++ (Linux, macOS or WSL2)
```

The box plays rendered clips from its own flash partition, `clips` (`firmware/partitions_gateway.csv`). Without them it
shows the same state and its cause on black, so everything above works as it is. A frame that cannot be read is covered the same
way and the clip goes on; after three in a row the words stay until the next reset.

`CHAKA_CAN_MODE` in `platformio.ini` picks the bus, and **both boards must use the same value**:

| Value | Bus |
|---|---|
| `0` | Two boards with transceivers |
| `1` | One open-drain wire with a 4.7 kΩ pull-up; bench only, unproven |
| `2` | Self-test: one board alone, no wires. Two boards in this mode do not talk to each other |

### 4. Join the boards and QNX

With both boards plugged into the PC by their UART ports, one command boots QNX, types the
distances of the sensors, checks every case on both boards and in QNX, and stops QNX at the end. If the motors have
power they turn: wheels off the ground first.

```bash
pip install pyserial
python tools/host/rehearse.py        # from Windows or Linux; --stay leaves QNX running to go on by hand
```

By hand, the commands are the ones of step 2, with the IP the box shows instead of `10.0.2.2` and without `fake_car.py`.
`slay takeover_guard` inside QNX should turn the box to `DRIVER`. The boards have not run the rule of the button yet: see
[Status](#status).

For the battery example, flash `bms_sim` instead of `test_bench` and run only `qnx/charge_guard/build/charge_guard`,
with the same IP: it takes the place of both processes and answers on `/dev/chaka`. Read it there: the box does not show
this example.

## Hardware

Two ESP32-S3 DevKitC-1 N16R8 and one SN65HVD230 CAN transceiver module (3.3 V) per board. The box also has a
2.8" ILI9341 SPI screen, a MAX98357A amplifier with a speaker, and a push button. The bare board runs `test_bench`, or
`bms_sim` for the battery example. The rows marked **not tested** build, but have not run on a board.

| Function | Board | GPIO |
|---|---|---|
| CAN TX → transceiver CTX | both | 18 |
| CAN RX ← transceiver CRX | both | 8 |
| Silence the simulated device: each press toggles it | `test_bench`, `bms_sim` | 0 (BOOT) |
| Driver takes the control or gives it back, button to GND | `test_bench` | 7, **not tested** |
| Test knobs, 10 kΩ from 3V3 to GND: laser, ultrasonic, confidence | `test_bench` | 1 / 2 / 4, **not tested** |
| VL53L0X laser SDA / SCL, powered from 3V3 | `test_bench` | 9 / 10, **not tested** |
| US-100 ultrasonic TRIG / ECHO, powered from 3V3, back jumper removed | `test_bench` | 11 / 12, **not tested** |
| Over-temperature fault: each press toggles it, button to GND | `bms_sim` | 7 |
| RGB LED (some boards need the "RGB" solder pad bridged) | `test_bench`, `bms_sim` | 48 |
| Say the current state, button to GND | `gateway` | 7 |
| Amplifier BCLK / LRC / DIN | `gateway` | 15 / 16 / 17 |
| Screen SCLK / MOSI / MISO / CS / DC / RST | `gateway` | 12 / 11 / 13 / 10 / 9 / 21 |

Wire CANH to CANH, CANL to CANL, and a common ground between the two boards. Each end needs 120 Ω, which most
modules already have: with the power off, CANH to CANL should read about 60 Ω.

### What the box shows

| Screen | Tone | Meaning |
|---|---|---|
| Green `AUTO` | rising | The autopilot may drive |
| Red `STOP` | low | There is an obstacle, or the sensors disagree and may be about to see one |
| Blue `DRIVER` | two equal | The human drives; the reason is below the word |
| Blue `DRIVER` with `No Wi-Fi`, `QNX lost` or `The guard is not answering` | two equal, if somebody else was driving | No fresh decision, so the person drives |

A tone plays once the new state holds for 300 ms; power-on is silent. The box button says the current state aloud.
On the serial port, and in the rehearsal, the last row has two other names: `UNSURE`, and `QNX LOST` when the link to QNX
was up and dropped.

### Why an ESP32-S3 and not a Raspberry Pi

The documented way to give QNX real pins is a Raspberry Pi 4 or 5. chaka opens another door: QNX 8.0 runs in QEMU on a
laptop, and two ESP32-S3 boards, small and low-cost, bring it a physical CAN bus, a screen, a speaker and a button. It is
a way to explore QNX with real hardware before buying a bigger board.

Low-cost does not mean careless. The ESP32-S3 does not run QNX, it is the hardware QNX talks to: every decision is made by
a QNX process, the car stops when no fresh answer arrives, and one command rehearses every case with the two real boards.

Only the ESP32-S3 has been tested here. The original ESP32 also has a CAN controller, but nobody has tried chaka on it.

### Parts

| Part | Quantity | For | State |
|---|---|---|---|
| ESP32-S3 DevKitC-1 N16R8 | 2 | The two nodes | In use |
| SN65HVD230 CAN module, 3.3 V | 2 | One per board | In use |
| 2.8" ILI9341 SPI screen, MAX98357A amplifier, speaker, push button | 1 each | The box | In use |
| Four-wheel-drive chassis with 4 motors | 1 | The car | **Pending**, COP 78,900 |
| 4x AA battery holder | 1 | The motors | **Pending**, COP 3,200 |
| L298N motor driver | 1 | The car | **Pending**, COP 9,900 |
| US-100 ultrasonic distance sensor | 1 | The car | **Pending**, COP 14,900 |
| VL53L0X laser distance sensor; it measures a single point | 1 | The car | **Pending**, COP 17,900 |

Prices are from one store in Bogotá, checked on 2026-12-12: COP 124,800 for the car, without shipping, the 4 AA cells
or the USB battery that powers both boards. The pins of the motors will be listed once they are tested.

## Where things are

| Path | What |
|---|---|
| `qnx/bridge/` | The bridge: `main.c` (resource manager), `can_text.c` (the text lines), `bridge_wire.c` (the datagrams) and its host tests |
| `qnx/takeover_guard/` | The demo guard: `main.c` (QNX), `takeover_policy.c` (the rule), `takeover_limits.h` (the numbers), `takeover_frames.c` (the bytes) and its host tests |
| `qnx/charge_guard/` | The battery example: `main.c` (QNX), `guard_policy.c` (the rule), `guard_wire.c` (the bytes) and its host tests |
| `qnx/echo_client/` | QNX client for the link test |
| `firmware/src/gateway/`, `firmware/src/test_bench/`, `firmware/src/bms_sim/` | The box, the simulated car and the simulated battery |
| `firmware/include/pins.h` | Every GPIO and panel constant |
| `firmware/lib/chaka_core/` | UDP wire format (`chaka_wire.h`), CAN frames of the two demos (`takeover_frames.h`, `demo_frames.h`), bench inputs (`car_inputs.h`), announced state (`announce.h`) and the clips of the box screen (`clip_pack.h`, `clip_player.h`); no Arduino |
| `firmware/host/` | The few Arduino calls that let the real firmware of both boards run on the PC; pins and timing are not covered |
| `firmware/echo_server/` | ESP32-S3 echo server for the link test against a board |
| `tools/qemu/` | Boot QNX in QEMU and run the tests there |
| `tools/host/rehearse.py` | The rehearsal: both boards and QNX, distances typed over serial, `PASS` or `FAIL` per case |
| `tools/host/` | PC stand-ins: `fake_car.py` for the two boards, `fake_gateway.py` and `fake_guard.py` for the battery example |
| `tools/voice/make_voice.ps1` | Regenerates the spoken states (`voice_clips.h`) with the offline Windows voice |

<details>
<summary>Serial commands (115200 baud)</summary>

| Board | Commands |
|---|---|
| `gateway` | `dump`, `ip`, `wifi on\|off`, `demo 0\|5-8`, `say`, `cue 0-4`, `mute 0\|1` (tones only), `rot 0-7`, `inv 0\|1`, `bgr 0\|1`, `spi 5-80`, `drive 0-3`, `hold 0\|1`, `tail 96-3000`, `intro` |
| `test_bench` | `source knobs\|sensors\|sim` (`sim` is forgotten at every reset), `laser on\|off\|<mm>`, `ultra on\|off\|<mm>` (mm only with `sim`), `pilot on\|off`, `qnx on\|off` (its decisions reach the car or not), `car on\|off`, `driver`, `conf <0-100>`, `speed <0-80> [right]`, `wheels left\|right\|both\|stop` |
| `bms_sim` | `mute`, `talk`, `fault ot\|ov\|cell`, `clear`, `soc <0-100>`, `led <gpio>` |

</details>

## Limits

- It is for learning and testing. QEMU and Wi-Fi give no real-time guarantees, and no timing figures are published.
- The autopilot and its confidence are simulated: this is not a self-driving system, and nothing here is for a real
  vehicle.
- A bench prototype: not certified, and no claim of compliance with any standard.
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

[Apache License 2.0](LICENSE). Copyright 2026 [@LuisAlejandroCR](https://github.com/LuisAlejandroCR).

The QNX SDP is not included: it has its own license from QNX. PlatformIO downloads the Arduino core and LovyanGFX, which
keep theirs.
