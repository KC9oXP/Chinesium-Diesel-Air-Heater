cmake_minimum_required(VERSION 3.20)
project(HeaterControl VERSION 0.3.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()
if(MSVC)
  add_compile_options(/W4 /utf-8)
  # Link the C++ runtime in, so the program is a single file.
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
else()
  add_compile_options(-Wall -Wextra)
  # Keeps the builder's folder names out of the program.
  add_compile_options(-ffile-prefix-map=${CMAKE_SOURCE_DIR}/=)
  if(MINGW)
    add_link_options(-static)
  endif()
endif()

add_library(core STATIC src/protocol.cpp src/session.cpp src/simulator.cpp)

enable_testing()
add_executable(tests tests/tests.cpp)
target_link_libraries(tests PRIVATE core)
add_test(NAME tests COMMAND tests)

if(WIN32)
  enable_language(RC)
  # The version is set once, in project() above.
  configure_file(src/app_version.h.in generated/app_version.h @ONLY)
  configure_file(src/app.manifest.in generated/app.manifest @ONLY)
  add_executable(HeaterControl WIN32
    src/main.cpp src/ble.cpp src/storage.cpp src/app.rc)
  target_compile_definitions(HeaterControl PRIVATE
    UNICODE _UNICODE NOMINMAX _WIN32_WINNT=0x0A00 _CRT_SECURE_NO_WARNINGS)
  target_include_directories(HeaterControl PRIVATE "${CMAKE_BINARY_DIR}/generated")
  target_link_libraries(HeaterControl PRIVATE
    core gdiplus comctl32 shell32 ole32 oleaut32 uuid runtimeobject)
  if(MSVC)
    # The manifest comes from app.rc.
    target_link_options(HeaterControl PRIVATE /MANIFEST:NO)
  else()
    # MinGW has no C++/WinRT headers of its own; see docs/BUILDING.md.
    set(CPPWINRT_INCLUDE_DIR "" CACHE PATH "Folder that contains winrt/base.h")
    if(CPPWINRT_INCLUDE_DIR)
      target_include_directories(HeaterControl SYSTEM PRIVATE "${CPPWINRT_INCLUDE_DIR}")
      target_compile_options(HeaterControl PRIVATE
        "-ffile-prefix-map=${CPPWINRT_INCLUDE_DIR}/=")
    endif()
    target_link_options(HeaterControl PRIVATE -municode -s)
  endif()
endif()
