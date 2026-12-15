<!-- README.md: portada de chaka para el jurado y para quien quiera replicarlo. Lleva lo mínimo: qué es, en qué va, dónde está
     QNX, cómo arrancarlo, los pines, los límites y el uso de IA. Es el único Markdown del repo.
     Solo describe lo que corre; lo demás dice "Pending". Los GPIO salen de firmware/include/pins.h. -->

<h1 align="center">chaka</h1>

<p align="center">
  <b>Real hardware for QNX 8.0 in QEMU, without a Raspberry Pi.</b><br>
  Two ESP32-S3 boards and a CAN bus on your desk; the decision is made by a QNX process on your laptop.<br>
  <i>Chaka</i> is Quechua for "bridge".
</p>

<p align="center"><a href="https://chaka-bridge.pages.dev/"><b>Try the demo in your browser</b></a>, with simulated data.<br><i>Demo video: pending. It will show the real boards.</i></p>

Your car is steering itself, and a truck has stopped ahead. The car has not seen it, and nothing warns you. The system that
makes the mistake can be the same one that tells you all is well.

chaka is a second opinion: a separate program that asks one thing, can this autopilot be believed right now? If not, it calls
the person, and if nobody answers, the car slows down to a stop.

It is a toy-size bench prototype, and its autopilot is simulated. **The small car is the test bench, not the limit:** the guard
does not know the size of the vehicle. It asks for two distances, how sure the autopilot is, and a sign of life from each, over
CAN, the network that cars already use inside. The goal is any vehicle with sensors that can drive itself. So far it has only been
tried on this one.

QNX 8.0 is free for non-commercial use and runs in QEMU, but a virtual machine has no pins. chaka brings the wires in: an
ESP32-S3 carries the frames of a CAN bus over Wi-Fi into QEMU, where the **bridge** turns the bus into a path. `cat
/dev/chaka/can` shows the frames, and writing a line sends one.

The demo on top is a **takeover guard**: a QNX process that hands the car from a simulated autopilot to the person when the
two distance sensors contradict each other, something goes silent, or the driver steps in.

```mermaid
flowchart LR
  SIM["<b>test_bench</b><br/>ESP32-S3<br/>the car"] <-->|"CAN, 125 kbit/s"| GW["<b>gateway</b> (the box)<br/>ESP32-S3, screen,<br/>speaker, button"]
  subgraph QNX["QNX 8.0 in QEMU"]
    B["<b>bridge</b>"] <-->|"/dev/chaka/can"| G["<b>takeover guard</b>"]
  end
  GW <-->|"Wi-Fi, UDP"| B
```

| Answer | When |
|---|---|
| `AUTO` | Everyone talks, both sensors agree, the way is clear, and the driver handed the car over |
| `STOP` | A sensor sees an obstacle close: the wheels are cut. `AUTO` returns by itself when it goes away |
| `TAKEOVER` | Something failed and a sensor still watches the road. The car keeps driving for ten seconds, unless an obstacle appears, and asks the person to take it; after four the warning gets stronger |
| `DRIVER` | The driver took the car, nobody answered the warning, or nobody is left to watch. The car slows down gently to a stop. `AUTO` returns only when the fault is gone **and** the driver presses the button. If nobody answered the warning, the first press only answers it, and the second one gives the car back |

The order is the one of UN Regulation No. 157 for automated lane keeping: warn, keep driving, and stop gently if nobody
answers. chaka follows that order; it is a toy car, and it is neither certified nor compliant. To take
over is to make it stop, or to drive it [from a phone](#5-drive-it-from-a-phone).

The person starts at the wheel: at power-on the box shows `DRIVER` and waits for QNX. If QNX was deciding and its answers stop, because
the Wi-Fi or QNX is down, the car slows down to a stop by itself, still braking for what its own sensors see, and the box shows
`UNSURE` and the cause; `AUTO` comes back the same way, with the button.

## Status

Last run on 2026-12-14.

| Piece | State | Check it with |
|---|---|---|
| Bridge and guard in QNX 8.0, with simulated boards | Runs | `tools/qemu/run_takeover_test.sh` |
| The two real boards, the CAN bus, Wi-Fi and QNX, with **typed distances** instead of sensors | Runs: 163 of 163 checks, every case but driving from a phone | `tools/host/rehearse.py` |
| Laser and ultrasonic sensors | Run: the two real sensors on the car board, with QNX deciding, and the page in `Live` showing what the box shows | — |
| Motors and the small car | The four wheels turn forward, with the car lifted. **Pending**: driving on the floor with its own batteries | — |
| Driving by hand from a phone | Runs on the PC, and an earlier version on the board, driven by a person with QNX deciding. **Pending**: this version on the board, and motors | `tools/host/check_remote_page.py` |
| [Web page](https://chaka-bridge.pages.dev/): the cases step by step, and a live view for the computer that runs QNX | Runs: a demo with **simulated data**, and a run recorded from the real QNX and boards, with the events typed by hand | `python web/live_server.py --simulate`, then `http://127.0.0.1:8013/` |
| Video | **Pending** | — |

## Where QNX is

| QNX API | File and function | What it does |
|---|---|---|
| `resmgr_attach()` | [`bridge/main.c`](qnx/bridge/main.c): `attach_devices()`, `on_can_read()`, `on_can_write()` | The bus as `/dev/chaka/can`; two readers both see every frame |
| Delayed `MsgReply()`, unblock pulse, `iofunc_notify()` | [`bridge/main.c`](qnx/bridge/main.c): `wake_readers()`, `on_can_unblock()`, `on_can_notify()` | A read waits for a frame without holding the bridge; `select()` works on the bus |
| `select_attach()` | [`takeover_guard/main.c`](qnx/takeover_guard/main.c): `find_bridge()`, `on_bridge()` | Frames reach the guard's only thread as events |
| `timer_create()` with a pulse | [`takeover_guard/main.c`](qnx/takeover_guard/main.c): `attach_timer()`, `push_back()`, `on_deadline()` | One deadline for the car and one for the autopilot: silence is a fault |
| `resmgr_attach()` | [`takeover_guard/main.c`](qnx/takeover_guard/main.c): `attach_decision()`, `on_read()` | `cat /dev/chaka/decision` tells who drives and why |
| None, on purpose | [`takeover_policy.c`](qnx/takeover_guard/takeover_policy.c): `takeover_decide()` | The rule, in plain C, so it can also be tested on a PC |

`qnx/charge_guard/` is a second, smaller example: a battery charge guard that talks to the box directly.

## Run it

| | |
|---|---|
| QNX version | 8.0.0 (SDP 8.0, free [QNX Everywhere](https://www.qnx.com/products/everywhere/) non-commercial license) |
| Target | QEMU x86_64 8.2 inside WSL2 (Ubuntu 24.04); KVM is not needed |
| Toolchain | `qcc -Vgcc_ntox86_64` |

### 1. Prepare QNX, once

Install SDP 8.0 in `~/qnx800` inside WSL2 ([how](https://qnx.software/en/blog/2026/using-qnx-sdp-with-wsl2-on-windows)), then
build the image in `~/qnx-work/vm`, where the scripts look for it:

```bash
sudo apt install -y qemu-system-x86 make g++ python3
[ -f ~/.ssh/id_ed25519 ] || ssh-keygen -t ed25519 -N "" -f ~/.ssh/id_ed25519
source ~/qnx800/qnxsdp-env.sh
mkdir -p ~/qnx-work/vm && cd ~/qnx-work/vm
image() { mkqnximage --type=qemu --arch=x86_64 --graphics=no --ssh-ident=$HOME/.ssh/id_ed25519.pub --build; }
image
# Without KVM, sshd crashes inside the guest: use the generic C code of OpenSSL, and build the image again.
echo 'OPENSSL_ia32cap=0 /system/bin/sshd -f /system/etc/ssh/sshd_config' >> local/snippets/post_start.custom
echo 'export OPENSSL_ia32cap=0' >> local/snippets/profile.custom
image
```

### 2. Try it with no boards

Inside WSL2, from the root of this repository:

```bash
bash tools/qemu/run_takeover_test.sh        # builds, boots QNX, runs every case, stops QEMU
python3 tools/host/rehearse.py --no-boards  # the same with the real firmware of both boards, built for the PC
```

### 3. Flash the boards

Needs [PlatformIO](https://platformio.org/). Use the UART USB port of each board.

```bash
cd firmware
cp src/gateway/secrets.h.example src/gateway/secrets.h   # fill in your 2.4 GHz Wi-Fi by hand; git-ignored
pio run -e test_bench -t upload --upload-port <PORT_B>
pio run -e gateway -t upload --upload-port <PORT_A>
```

The box plays rendered clips from its `clips` partition. Without them it shows the same words on black.

### 4. Join the boards and QNX

With both boards plugged into the PC, one command boots QNX, types the distances, checks every case and stops QNX. If the
motors have power they turn: wheels off the ground first.

```bash
pip install pyserial
python tools/host/rehearse.py        # from Windows or Linux; --stay leaves QNX running to go on by hand
```

### 5. Drive it from a phone

The car opens its own Wi-Fi, so this needs no router, no internet, no app and no QNX.

1. On the serial port of the car, type `wifi`. It prints the network, its password and the address. The board makes the
   password once, by itself.
2. On the phone, join `chaka-remote` with that password. If the phone says that there is no internet, stay on it.
3. Open `http://192.168.4.1` and turn the phone sideways.
4. Press the brake. `HOLD` comes on and keeps it pressed, so both thumbs are free: move the lever to `D` and press the throttle,
   which lets it go. `−` and `+` on the wheel change the top speed: 40, 60 or 80 % of the power.

Touching the wheel, a pedal, a paddle or the lever takes the car from the autopilot, also while it waits for an obstacle to
leave. `Give to autopilot` does the same as the button on the car; keep the page open until the car sets off, about a second
later, because the car stays with you if the phone is gone by then. The brake always stops the car at once. It also stops if the
phone is locked, leaves the page or loses the network; and for an obstacle while it goes forward, and then only `R` moves it. What
the phone sent before the network came back moves nothing. One phone drives and one more can watch.

With one sensor that does not answer, `D` goes at 40 % only and the box and the page say so; the other one still stops the car.
If only one of the two sees something, the first press stops, and after releasing the throttle the next one goes on at 40 %. Each
press with one sensor alone lasts 2 s at most, and the autopilot never takes the car with one sensor. The serial port of the car
writes down each case: what each sensor saw, the presses and how long it went forward.

To try the page with no board, run `python3 tools/host/fake_remote.py` in WSL2 and open `http://localhost:8090`.
`python tools/remote/cut_pieces.py FOLDER` makes the pictures of the wheel, the lever and the pedals again from new photos.

### 6. Watch it on the page

`Live` on the page shows what the screen of the box shows, with the two distances and whether the wheels turn. It only reads:
nothing on the page can move the car. From a new folder, after steps 1 to 4 once:

```bash
git clone https://github.com/LuisAlejandroCR/chaka
cd chaka
python tools/host/rehearse.py --stay   # checks the boards, then leaves QNX, the bridge and the guard running
python web/live_server.py --qnx        # in another terminal; it prints the address of the page on this computer
```

Open that address, or open `Live` on the public page and press `Connect live`. It looks first on this computer and then for
the car of the author. If nothing answers, the page stays on the card and says, row by row, what is missing: the page, the
server on this computer, or QNX. Chrome and Edge ask once before a public page may read this computer: choose `Allow`. To see
`Live` with no boards, run `python web/live_server.py --simulate`.

## Hardware

Two ESP32-S3 DevKitC-1 N16R8, each with an SN65HVD230 CAN module (3.3 V). Wire CANH to CANH, CANL to CANL and a common ground;
with the power off, CANH to CANL should read about 60 Ω.

| Function | Board | GPIO |
|---|---|---|
| CAN TX → CTX / CAN RX ← CRX | both | 18 / 8 |
| Driver button, to GND | `test_bench` | 7 |
| VL53L0X laser SDA / SCL, from 3V3 | `test_bench` | 9 / 10 |
| US-100 ultrasonic TRIG / ECHO, from 3V3, back jumper removed | `test_bench` | 11 / 12 |
| L298N IN1 / IN2 (left motors) / IN3 / IN4 (right motors) | `test_bench` | 13 / 14 / 21 / 47 |
| L298N ENA / ENB, speed as PWM, jumpers removed, each with 10 kΩ to GND | `test_bench` | 40 / 41 |
| Screen SCLK / MOSI / MISO / CS / DC / RST (2.8" ILI9341) | `gateway` | 12 / 11 / 13 / 10 / 9 / 21 |
| Amplifier BCLK / LRC / DIN (MAX98357A) | `gateway` | 15 / 16 / 17 |
| Say the current state, button to GND | `gateway` | 7 |

The rest of the pins are in [`pins.h`](firmware/include/pins.h). Each board answers an unknown serial command with the list of the
ones it has (115200 baud).

## Limits

- It is for learning and testing. QEMU and Wi-Fi give no real-time guarantees, and no timing figures are published.
- The autopilot and its confidence are simulated: this is not a self-driving system, and nothing here is for a real vehicle.
- A bench prototype: not certified, and no claim of compliance with any standard.

## AI use

**Claude Code** was used for research, code, tests and documentation in every folder of this repository. **Gemini** made the first
design of the box's screen, the look of the phone control, the pictures of its wheel, lever and pedals, and the still pictures behind
the films of the page, which were made in Blender. The voice of the box is synthetic, from **ElevenLabs**. There is no AI model in the
decision, on purpose. The author chose the problem, the scope
and the limits, and answers for the result.

**Prior work.** The author already had reference notes on this board and its screen: the pinout, the panel driver and the settings that keep
the picture the right way up. From there come the pins of the box in `pins.h` and one short settings file, `lgfx_panel.h`, reused
from an earlier personal project. The rest of the firmware, and everything in QNX and on the web, was written for this hackathon from
December 2026.

## License

[Apache License 2.0](LICENSE). Copyright 2026 [@LuisAlejandroCR](https://github.com/LuisAlejandroCR), built for the
[QNX Global Hackathon](https://qnx.devpost.com/). The QNX SDP has its own license from QNX and is not included.
