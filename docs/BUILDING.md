# Building

Written in C++20. Bluetooth goes through C++/WinRT, Microsoft's C++ interface to
the Windows Bluetooth LE API.

## Visual Studio

Not tried yet; the program has only been built with MinGW so far. Visual Studio
2022 with "Desktop development with C++" and a Windows SDK should be enough,
because the SDK includes the C++/WinRT headers.

    cmake -B build
    cmake --build build --config Release
    ctest --test-dir build -C Release

## MinGW-w64

Built with GCC 13 on Ubuntu 24.04. MinGW has no C++/WinRT headers, so generate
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
