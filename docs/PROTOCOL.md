# Heater Bluetooth protocol

Worked out from AirHeaterBLE 2.4.0 (`com.clj.blesample`). Polling and the `AA 55`
status packet are confirmed on one real heater, and so are power on, power off
and set level. Temperature mode, the second packet variant, the self check and
shutdown steps and the faults are not.

- Service `0000ffe0-0000-1000-8000-00805f9b34fb`
- Characteristic `0000ffe1-0000-1000-8000-00805f9b34fb`, for both writing
  commands and receiving status notifications
- The app lists devices whose name contains `BYD`

The app writes one command every second. When it has nothing to change it sends
a poll. Each notification is one complete status packet.

## Command (8 bytes)

| Byte | Meaning |
| --- | --- |
| 0-1 | `AA 55` |
| 2 | Passcode / 100 |
| 3 | Passcode % 100 |
| 4 | Command |
| 5 | Value |
| 6 | 0 |
| 7 | Sum of bytes 2-6, low 8 bits |

| Command | Value |
| --- | --- |
| 1 Poll | 0 |
| 2 Set mode | 1 level, 2 temperature |
| 3 Power | 1 on, 0 off |
| 4 Set value | Level 1-10, or temperature 8-36 C, depending on the mode |

Example, poll with passcode 1234: `AA 55 0C 22 01 00 00 2F`

## Status

Two-byte values are low byte first.

| Byte | Meaning |
| --- | --- |
| 0-1 | `AA 55`; anything else means the second variant |
| 2 | Command being answered. The app takes 2, 3 or 4 as confirmation |
| 3 | 0 off, 1 on, 2 fault |
| 4 | Fault, used to choose the description |
| 5 | Step: 3 heating, 1 self check, 2 ignition, 4 shutdown. The app also calls 0 heating, but a real heater reports 0 right after a start |
| 6-7 | Altitude in metres |
| 8 | Mode: 1 level, anything else temperature |
| 9 | Set level or set temperature |
| 10 | In temperature mode, current level minus 1 |
| 11-12 | Supply voltage x 10 |
| 13-14 | Heater shell temperature, signed, C |
| 15-16 | Room temperature, signed, C |
| 17 | Second variant only: fault number to display |
| last | Sum of byte 3 up to the byte before this one, low 8 bits |

The app does not state a packet length. This program needs at least 18 bytes, or
19 for the second variant, because those are the bytes the app reads. It also
rejects a run state other than 0, 1 or 2.

## Faults

1 failed to start, 2 fuel level, 3 supply voltage, 4 overheat sensor, 5 inlet
temperature sensor, 6 fuel pump disconnected, 7 fan or motor, 8 ignition,
9 overheat protection, 10 overheat sensor.

## Staying connected from Windows

Seen on Windows 10 build 19045 with one heater, whose FFE1 characteristic has
properties `0x1E` (read, write, write without response, notify):

- Connecting, finding the characteristic, subscribing and sending one poll works
  if it all happens within about 0.4 s. The answer takes about 0.1 s.
- After that, every read and write waits without end, even if the program sends
  nothing at all. About 30 s after connecting, the link drops.
- Waiting before writing, using cached services, holding a `GattSession` open,
  and writing with or without response make no difference. Pairing fails.
- Closing the connection right after the answer is reliable, but Windows still
  holds the link, and the heater stays invisible, for about 31 s.
- Turning the PC's Bluetooth radio off and on frees the link at once. The heater
  was visible again 4 to 7 s after the visit, in 4 of 4 tries.
- Keeping the characteristic object and writing to it once the heater is back
  does not reconnect.
- `IOCTL_BTH_DISCONNECT_DEVICE` is refused with error 1167.

The likely cause is a request that Windows sends by itself while exploring the
device and that the heater never answers: 30 s is Bluetooth's limit for an
unanswered request. Which request it is has not been captured.

## Open questions for a real heater

- What it does when the passcode is wrong. Silence is assumed.
- Whether clearing a fault with "off" works. The app sends it.
- Whether steps and faults match the descriptions above.
