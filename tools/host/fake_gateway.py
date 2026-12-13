#!/usr/bin/env python3
"""fake_gateway.py: a stand-in for the two ESP32-S3 boards (gateway and bms_sim), to test the QNX charge guard
without hardware. Runs in WSL2 or Linux, where the QEMU guest reaches it as 10.0.2.2:7100. Standard library only.
It speaks chaka-udp v1 (firmware/lib/chaka_core/chaka_wire.h) and prints the state a box for this example would show; the
real one only shows the car. No CAN bus here.

Usage:  python3 tools/host/fake_gateway.py [--bind 127.0.0.1] [--port 7100]
Commands on stdin, the first ones as in the bms_sim serial console:
  mute | talk             the battery goes completely silent | talks again
  fault ot|ov|cell        raise a fault (status, limits and rejected requests) | "clear" removes them
  soc <0-100>             at 100 the battery also rejects requests, like bms_sim
  reject on|off           answer every request with Reject while looking healthy
  noack on|off            keep sending status but never answer a request
  quit
"""
import argparse
import select
import socket
import struct
import sys
import time

MAGIC, VERSION = b"CH", 1
HELLO, CAN_RX, CAN_TX, STATUS = 1, 2, 3, 4
ID_BMS_STATUS, ID_BMS_LIMITS, ID_BMS_ACK = 0x110, 0x111, 0x112
ID_CHARGE_REQUEST, ID_GUARD_DECISION = 0x210, 0x220
BOX = {0: "BLOCK", 1: "CHARGE"}
REASONS = {1: "BMS silent", 2: "BMS fault", 3: "BMS rejected", 4: "no BMS ack", 5: "battery full", 6: "BMS handshake ok"}
FAULTS = {"ot": 1, "ov": 2, "cell": 4}
QNX_WINDOW, DECISION_WINDOW, REQUEST_WINDOW = 1.5, 1.0, 1.5  # seconds, as in the firmware


class Bms:
    """The battery: same frames, periods and answers as firmware/src/bms_sim/main.cpp, with a fixed state of charge."""

    def __init__(self):
        self.muted = self.reject = self.noack = False
        self.faults, self.soc, self.counter = 0, 42, 0
        self.last_accept = None

    def status(self, now):
        charging = not self.faults and self.last_accept is not None and now - self.last_accept < REQUEST_WINDOW
        state = 3 if self.faults else 2 if charging else 1
        pack_dv = round((3.30 + 0.90 * self.soc / 100) * 13 * 10)
        self.counter = (self.counter + 1) & 0xFF
        return struct.pack("<BBHhBB", state, self.soc, pack_dv, 50 if charging else 0, 27 + 40, self.counter)

    def limits(self):
        return struct.pack("<HHB", 546, 100, self.faults)

    def ack(self, counter, now):
        accept = not self.faults and self.soc < 100 and not self.reject
        self.last_accept = now if accept else None
        return bytes([counter, 0 if accept else 1, self.faults])

    def command(self, line):
        word, _, arg = line.partition(" ")
        if word in ("mute", "talk") and not arg:
            self.muted = word == "mute"
        elif word == "fault" and arg in FAULTS:
            self.faults |= FAULTS[arg]
        elif word == "clear" and not arg:
            self.faults = 0
        elif word == "soc" and arg.isdigit() and int(arg) <= 100:
            self.soc = int(arg)
        elif word in ("reject", "noack") and arg in ("on", "off"):
            setattr(self, word, arg == "on")
        else:
            print("commands: mute | talk | fault ot|ov|cell | clear | soc <0-100> | reject on|off | noack on|off | quit")
            return
        print(f"bms: {line}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--bind", default="127.0.0.1", help="the QEMU guest reaches the loopback of WSL2 as 10.0.2.2")
    ap.add_argument("--port", type=int, default=7100)
    a = ap.parse_args()
    sys.stdout.reconfigure(line_buffering=True)

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind((a.bind, a.port))
    sock.setblocking(False)
    bms, peer, shown = Bms(), None, None
    start = time.monotonic()
    last = {"qnx": None, "decision": None, "status": start, "limits": start, "gw": start}
    decision = (0, 0)
    seq = rx_frames = tx_frames = 0
    inputs = [sock, sys.stdin]

    def send(msg_type, payload):
        nonlocal seq
        if peer is not None and last["qnx"] is not None and now - last["qnx"] < QNX_WINDOW:
            sock.sendto(MAGIC + struct.pack("<BBI", VERSION, msg_type, seq & 0xFFFFFFFF) + payload, peer)
            seq += 1

    def from_bus(can_id, data):
        nonlocal rx_frames
        if not bms.muted:
            rx_frames += 1
            send(CAN_RX, struct.pack("<IB", can_id, len(data)) + data.ljust(8, b"\0"))

    print(f"fake_gateway: udp {a.bind}:{a.port}, waiting for a guard")
    while True:
        ready, _, _ = select.select(inputs, [], [], 0.01)
        now = time.monotonic()
        if sys.stdin in ready:
            line = sys.stdin.readline()
            if not line:
                inputs.remove(sys.stdin)  # no more commands: keep serving until killed
            elif line.strip() == "quit":
                return
            elif line.strip():
                bms.command(line.strip())
        while sock in ready:
            try:
                buf, sender = sock.recvfrom(64)
            except BlockingIOError:
                break
            msg_type = buf[3] if len(buf) >= 8 else 0
            if buf[:2] != MAGIC or buf[2] != VERSION or len(buf) != {HELLO: 8, CAN_TX: 21}.get(msg_type):
                print(f"fake_gateway: BAD datagram {buf.hex(' ')}")
                continue
            if sender != peer:
                peer = sender
                print("fake_gateway: a guard subscribed")
            last["qnx"] = now
            if msg_type == HELLO:
                continue
            tx_frames += 1
            can_id, dlc = struct.unpack_from("<IB", buf, 8)
            data = buf[13:13 + dlc]
            if can_id == ID_CHARGE_REQUEST and dlc == 4 and data[0] == 1:
                if not bms.noack and not bms.muted:
                    from_bus(ID_BMS_ACK, bms.ack(data[3], now))
            elif can_id == ID_GUARD_DECISION and dlc == 3 and data[0] in BOX and data[1] in REASONS:
                decision, last["decision"] = (data[0], data[1]), now
            else:
                print(f"fake_gateway: BAD frame {can_id:03X} [{dlc}] {data.hex(' ')}")

        if now - last["status"] >= 0.1:
            last["status"] = now
            from_bus(ID_BMS_STATUS, bms.status(now))
        if now - last["limits"] >= 0.5:
            last["limits"] = now
            from_bus(ID_BMS_LIMITS, bms.limits())
        if now - last["gw"] >= 1.0:
            last["gw"] = now
            send(STATUS, struct.pack("<BBBxIIII", 1, 0, 0, rx_frames, tx_frames, 0, int((now - start) * 1000)))

        # A stale decision or a lost guard is UNSURE, never the last answer. The real box does not show this example.
        linked = last["qnx"] is not None and now - last["qnx"] < QNX_WINDOW
        fresh = last["decision"] is not None and now - last["decision"] < DECISION_WINDOW
        box = f"{BOX[decision[0]]} ({REASONS[decision[1]]})" if linked and fresh else "UNSURE"
        if box != shown:
            shown = box
            print(f"box: {box}")


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        sys.exit(0)
