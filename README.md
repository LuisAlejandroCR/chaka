# chaka

*Chaka* is Quechua for "bridge". A physical CAN bus brought into **QNX 8.0 running in QEMU** on a Windows PC,
with two ESP32-S3 boards and no Raspberry Pi.

- `bms_sim` (ESP32-S3) plays a battery management system on the bus.
- `gateway` (ESP32-S3 + 2.8" screen) bridges the bus to QNX over Wi-Fi/UDP and shows what QNX decided.
- QNX runs the charge guard: **no fresh communication and acknowledgment from the BMS, no charging.**

Status: **work in progress.** What exists today is the ESP32 firmware and a PC stand-in for the guard; the QNX
side is not in this repository yet. Nothing here has been run on the boards yet.

| Path | What |
|---|---|
| `firmware/` | PlatformIO project: `gateway`, `bms_sim`, host tests of `lib/chaka_core` |
| `hardware/WIRING.md` | Wiring in the three bus modes and the bring-up order |
| `docs/PROTOCOL.md` | chaka-udp v1 and the demo CAN frames |
| `tools/host/fake_guard.py` | PC stand-in for the QNX guard, for bring-up only |

```bash
cd firmware
pio run -e bms_sim -t upload      # bare board, UART port
pio run -e gateway -t upload      # the box, native USB port (needs src/gateway/secrets.h for Wi-Fi)
pio test -e native                # host tests
```

The CAN layout is a demo protocol of our own, not a standard. No timing or latency figures are published.
