# Heater Control

A small Windows program that controls a diesel air heater over Bluetooth LE. It
does the same job as the Android app "AirHeaterBLE" 2.4.0, for heaters that
advertise a Bluetooth name containing `BYD`.

**[Download the latest version for Windows](https://github.com/KC9oXP/Chinesium-Diesel-Air-Heater/releases/latest)**:
under Assets, get one of these.

| File | What it is |
| --- | --- |
| `HeaterControl-<version>-windows-setup.exe` | Installer. Adds a Start menu shortcut and an uninstaller; needs no administrator rights. |
| `HeaterControl-<version>-windows-portable.zip` | Portable. Unzip it and run `HeaterControl.exe`. |

There is no Linux package, because the program uses the Windows Bluetooth and
window system directly. The files are not signed, so Windows may show a warning.

> **Only partly tested with a real heater.** Reading the status, turning the
> heater on and off and changing the level work on one heater. Temperature mode
> and the fault messages come from studying the Android app and have only been
> run against a simulated heater. Stay beside the heater, with its own control
> panel in reach, until you have checked every function.

**Carbon monoxide kills.** Never run the heater in a closed space, vent its
exhaust outside, and keep a CO alarm nearby. Do not rely on this program, or on
Bluetooth, to turn the heater off.

## Use

Needs 64-bit Windows 10 version 2004 or later and a Bluetooth LE adapter.

1. Close the phone app. The heater accepts one connection at a time.
2. Start Heater Control, choose **Find heater**, pick your heater and choose
   **Connect**. If it is not listed, tick **Show all Bluetooth devices**.
3. If the heater does not answer, check the passcode in **Settings**. It starts
   as 1234.

Hold the power button for about two seconds to turn the heater on or off.
**Commands can take about 30 seconds to reach the heater**, and readings refresh
about every 30 seconds while the heater is on and once a minute while it is off;
see [Why it is slow](#why-it-is-slow). To stop the heater at once, use its own
control panel. While a start is waiting to be sent, holding the button again
cancels it.

**Fast commands**, in Settings, cuts the wait to about 7 to 10 seconds by turning
the PC's Bluetooth off and on when you press a button. That briefly disconnects
every Bluetooth mouse, keyboard and headset, so it is off by default.

The level, temperature and mode buttons work while the heater is on.
The **°C / °F** switch changes how temperatures are shown. The heater itself
only accepts whole degrees Celsius, so in Fahrenheit the target moves about 2
degrees per press.

**Demo** in the Find heater window shows a pretend heater.

Closing the program does not turn the heater off.

## Why it is slow

On the PC and heater tested, Windows 10 gets stuck about half a second after
connecting, blocks all further messages, and holds the connection for about 30
seconds. The phone app does not have this problem. So the program makes short
visits: it connects, sends one message, gets one answer and disconnects before
Windows gets stuck. It then has to wait for Windows to let go. On a PC where
Windows lets go at once, visits are 3 seconds apart instead.

The phone app cannot connect while Windows holds the heater. Choose
**Disconnect** and wait half a minute before using it.

## Which heaters work

Heaters sold under one brand can use different Bluetooth protocols, and Hcalory
is one of the brands where that happens. This program speaks only the protocol
in [docs/PROTOCOL.md](docs/PROTOCOL.md). If the AirHeaterBLE app works with your
heater, this program is meant to as well.

## Where it differs from the phone app

- **Raise** and **Lower** start from the level the heater reports. The phone app
  can start from its own stale number and jump to a different level.
- An unconfirmed command is tried a limited number of times (twice for turning
  on, 10 times for turning off, otherwise 3), then you are told. The phone app
  repeats it without limit.
- A start that cannot be delivered within 90 seconds is dropped, so the heater
  cannot light long after you pressed the button.
- Buttons lock when the heater has not reported for two and a half minutes.
- The app's voice and language settings are left out. They do nothing in the
  version that was studied.

## Settings and log

Settings, including the passcode in plain text, are in
`%APPDATA%\Heater Control`. The log is in `%LOCALAPPDATA%\Heater Control`. It
holds the heater's Bluetooth address and its replies, but not the passcode. Uninstalling leaves both in place.

## Building

See [docs/BUILDING.md](docs/BUILDING.md), which also covers making a release.

## License

MIT; see [LICENSE](LICENSE). The built program also contains code from other
projects, listed in [THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt).

This is an independent project with no connection to Hcalory or the makers of
AirHeaterBLE. It contains none of their code or artwork.
