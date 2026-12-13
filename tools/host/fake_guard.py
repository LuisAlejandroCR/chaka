#!/usr/bin/env python3
"""fake_guard.py: a stand-in for the QNX charge guard, run on the PC, to bring up the gateway and the BMS
simulator without QNX. Standard library only. It is NOT the judged part: the guard that counts runs in C on
QNX 8.0 (qnx/charge_guard) and keeps the same policy and wire format (firmware/lib/chaka_core/chaka_wire.h).

Usage:  python tools/host/fake_guard.py <gateway-ip> [--port 7100] [--no-charge] [--quiet]
"""
import argparse
import socket
import struct
import sys
import time

MAGIC, VERSION = b"CH", 1
HELLO, CAN_RX, CAN_TX, STATUS = 1, 2, 3, 4
ID_BMS_STATUS, ID_BMS_LIMITS, ID_BMS_ACK = 0x110, 0x111, 0x112
ID_CHARGE_REQUEST, ID_GUARD_DECISION = 0x210, 0x220
BLOCK, ALLOW, UNKNOWN = 0, 1, 2
REASONS = {1: "BMS silent", 2: "BMS fault", 3: "BMS rejected", 4: "no BMS ack", 5: "battery full", 6: "BMS handshake ok"}
BMS_WINDOW, ACK_WINDOW = 0.5, 1.0


def header(msg_type, seq):
    return MAGIC + struct.pack("<BBI", VERSION, msg_type, seq)


def can_tx(seq, can_id, data):
    payload = struct.pack("<IB", can_id, len(data)) + bytes(data).ljust(8, b"\0")
    return header(CAN_TX, seq) + payload


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("gateway")
    ap.add_argument("--port", type=int, default=7100)
    ap.add_argument("--no-charge", action="store_true", help="never ask to charge (the decision stays BLOCK)")
    ap.add_argument("--quiet", action="store_true")
    a = ap.parse_args()

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setblocking(False)
    dest = (a.gateway, a.port)
    seq = req_counter = dec_counter = 0
    last_bms = last_hello = last_req = last_dec = last_print = 0.0
    soc = faults = bms_state = 0
    pending = {}  # request counter -> time sent
    last_ack = None  # (accepted, time)
    gw_status = None
    lost = 0
    last_rx_seq = None

    print(f"fake_guard -> {dest[0]}:{dest[1]}  (Ctrl+C to stop)")
    while True:
        now = time.monotonic()
        try:
            while True:
                buf, _ = sock.recvfrom(64)
                if len(buf) < 8 or buf[:2] != MAGIC or buf[2] != VERSION:
                    continue
                msg_type, rseq = buf[3], struct.unpack_from("<I", buf, 4)[0]
                if last_rx_seq is not None and rseq > last_rx_seq + 1:
                    lost += rseq - last_rx_seq - 1
                last_rx_seq = rseq
                if msg_type == STATUS and len(buf) == 28:
                    gw_status = struct.unpack_from("<BBBxIIII", buf, 8)
                elif msg_type == CAN_RX and len(buf) == 21:
                    word, dlc = struct.unpack_from("<IB", buf, 8)
                    can_id, data = word & 0x1FFFFFFF, buf[13:13 + dlc]
                    if can_id == ID_BMS_STATUS and dlc == 8:
                        last_bms, bms_state, soc = now, data[0], data[1]
                    elif can_id == ID_BMS_LIMITS and dlc == 5:
                        faults = data[4]
                    elif can_id == ID_BMS_ACK and dlc == 3 and data[0] in pending:
                        pending.pop(data[0])
                        last_ack = (data[1] == 0, now)
                    if not a.quiet:
                        print(f"  rx {can_id:03X} [{dlc}] {data.hex(' ')}")
        except BlockingIOError:
            pass

        if now - last_hello >= 0.5:
            last_hello = now
            sock.sendto(header(HELLO, seq), dest)
            seq += 1
        if not a.no_charge and now - last_req >= 0.5:
            last_req = now
            req_counter = (req_counter + 1) & 0xFF
            pending[req_counter] = now
            sock.sendto(can_tx(seq, ID_CHARGE_REQUEST, [1, 50, 0, req_counter]), dest)
            seq += 1

        # The policy: no fresh communication and acknowledgment from the BMS, no charging.
        overdue = any(now - t > ACK_WINDOW for t in pending.values())
        if now - last_bms >= BMS_WINDOW:
            decision, reason = BLOCK, 1
        elif faults or bms_state == 3:
            decision, reason = BLOCK, 2
        elif soc >= 100:  # before the ack checks: a full battery also rejects requests
            decision, reason = BLOCK, 5
        elif a.no_charge:
            decision, reason = BLOCK, 0
        elif last_ack and not last_ack[0]:
            decision, reason = BLOCK, 3
        elif overdue or not last_ack:
            decision, reason = BLOCK, 4
        else:
            decision, reason = ALLOW, 6
        pending = {k: t for k, t in pending.items() if now - t <= 3 * ACK_WINDOW}

        if now - last_dec >= 0.2:
            last_dec = now
            dec_counter = (dec_counter + 1) & 0xFF
            sock.sendto(can_tx(seq, ID_GUARD_DECISION, [decision, reason, dec_counter]), dest)
            seq += 1
        if now - last_print >= 1.0:
            last_print = now
            name = {BLOCK: "BLOCK", ALLOW: "ALLOW", UNKNOWN: "UNKNOWN"}[decision]
            gw = "no status yet" if gw_status is None else (
                f"bus {gw_status[0]} tec {gw_status[1]} rec {gw_status[2]} rx {gw_status[3]} drop {gw_status[5]}")
            print(f"{name:7s} {REASONS.get(reason, '-'):17s} soc {soc:3d}%  udp lost {lost}  gw: {gw}")
        time.sleep(0.01)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        sys.exit(0)
