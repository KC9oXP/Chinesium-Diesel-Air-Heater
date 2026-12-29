# Building

Written in C++20. Bluetooth goes through C++/WinRT, Microsoft's C++ interface to
the Windows Bluetooth LE API.

## Windows packages on your PC

Needs Visual Studio 2022 or later (or its Build Tools) with "Desktop development
with C++", which includes CMake and the Windows SDK, and Inno Setup 6. In
PowerShell, from the top folder of the repository:

    powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\packaging\windows\build-packages.ps1

That builds the program, runs the tests, and puts the installer, the portable zip
and `SHA256SUMS.txt` in `releases`. If Inno Setup is missing, install it with:

    winget install --id JRSoftware.InnoSetup --exact --source winget

## Making a release

`.github/workflows/build.yml` builds and tests both packages on every push. It
also installs, starts and uninstalls the program on a clean Windows machine.
Pushing a version tag, or using the button in step 4, publishes the packages, but only if all of that passes.

1. Change the version in `CMakeLists.txt`. It is not written anywhere else.
2. Write `docs/release-notes/v<version>.md`.
3. Push to `main` and wait for the build to pass.
4. Push the tag, for example `git tag v0.3.1` then `git push origin v0.3.1`. Or
   open the Build workflow under Actions on GitHub, choose **Run workflow** and
   keep `main`; that makes the tag for you.

The tag must match the version in `CMakeLists.txt`, or nothing is published.

## MinGW-w64

Used for 0.3.0 and earlier, with GCC 13 on Ubuntu 24.04. MinGW has no C++/WinRT headers, so generate
them with the `cppwinrt` tool (https://github.com/microsoft/cppwinrt) from the
`.winmd` files in the `Microsoft.Windows.SDK.Contracts` NuGet package:

    cppwinrt -in <package>/ref/netstandard2.0 -out <headers>
    cmake -B build -DCPPWINRT_INCLUDE_DIR=<headers> \
      -DCMAKE_SYSTEM_NAME=Windows \
      -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++-posix \
      -DCMAKE_RC_COMPILER=x86_64-w64-mingw32-windres
    cmake --build build

## Layout

| File | Purpose |
| --- | --- |
| `src/protocol` | Builds commands and reads status packets |
| `src/session` | Decides what to send on each visit, when to retry, when to lock buttons |
| `src/ble` | Bluetooth scanning and short visits to the heater |
| `src/main.cpp` | The window |
| `src/storage` | Settings and log |
| `src/simulator` | Pretend heater for the demo and the tests |
| `tests` | Tests for `protocol` and `session`; no Bluetooth needed |
