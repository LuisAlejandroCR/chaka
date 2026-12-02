<!-- PROTOCOL.md: the two small protocols of chaka — chaka-udp v1 (gateway <-> QNX over UDP) and the demo CAN
     frames (BMS simulator <-> charge guard). Mirrors firmware/lib/chaka_core. -->

# Protocols

## chaka-udp v1 (gateway ⇄ QNX)

One UDP datagram = one message, little-endian. The gateway listens on port **7100**. QNX is the client:
it sends `HELLO` every 500 ms and the gateway answers to the address and port that message came from, so the
replies cross the QEMU and WSL2 NATs on the path QNX opened. Three missed `HELLO`s = link lost.
UDP gives no delivery or order guarantee: `seq` lets the receiver count gaps. No latency is claimed.

| Offset | Size | Field |
|---|---|---|
| 0 | 2 | magic `"CH"` |
| 2 | 1 | version = 1 |
| 3 | 1 | type: 1 HELLO, 2 CAN_RX, 3 CAN_TX, 4 STATUS |
| 4 | 4 | seq (per sender) |

| Type | Direction | Payload | Total |
|---|---|---|---|
| HELLO | QNX → gw | none | 8 |
| CAN_RX | gw → QNX | id u32 (bit 31 extended, bit 30 remote), dlc u8, data[8] zero-padded | 21 |
| CAN_TX | QNX → gw | same as CAN_RX | 21 |
| STATUS | gw → QNX, 1 Hz | bus_state u8 (0 stopped, 1 running, 2 recovering, 3 bus-off), tec u8, rec u8, pad u8, rx u32, tx u32, dropped u32, uptime_ms u32 | 28 |

## Demo CAN frames (125 kbit/s, 11-bit ids)

**Our own demo layout, not a vendor or standard BMS protocol.**

| Id | From | Period | DLC | Bytes |
|---|---|---|---|---|
| 0x110 BMS_STATUS | BMS | 100 ms | 8 | state (0 boot, 1 ready, 2 charging, 3 fault) · SoC % · pack V ×10 u16 · current A ×10 i16 (+ = charging) · max temp °C + 40 · counter |
| 0x111 BMS_LIMITS | BMS | 500 ms | 5 | max charge V ×10 u16 · max charge A ×10 u16 · faults (1 over-temp, 2 over-voltage, 4 cell imbalance) |
| 0x112 BMS_ACK | BMS | per request | 3 | request counter · result (0 accept, 1 reject) · faults |
| 0x210 CHARGE_REQUEST | guard | 500 ms | 4 | cmd (0 stop, 1 start) · current A ×10 u16 · counter |
| 0x220 GUARD_DECISION | guard | 200 ms | 3 | decision (0 block, 1 allow, 2 unknown) · reason · counter |

Reasons: 1 BMS silent · 2 BMS fault · 3 BMS rejected · 4 no BMS ack · 5 battery full · 6 handshake ok.

## The policy (lives in the guard, never in the gateway)

Allow charging only while all hold: a `BMS_STATUS` newer than 500 ms, no fault bits, the last request
acknowledged with accept and no request unanswered for more than 1 s, SoC below 100 %. Anything else is BLOCK.
The BMS is fail-closed on its side too: it stops charging if requests stop for 1.5 s. The gateway screen shows
`NO DECISION` when the guard's decision is older than 1 s or the guard stopped sending `HELLO`.
