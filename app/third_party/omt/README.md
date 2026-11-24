# Open Media Transport (OMT)

From https://github.com/openmediatransport — release v1.0.0.19 of libomtnet
(OpenMediaTransport.Binaries.Release.v1.0.0.19.zip, 2026-08-24), MIT license (LICENSE.txt).

- `libomt.h`: the C API, as released, without its `#pragma comment(lib, "libomt.lib")` (obsMix loads
  the library at run time, see `app/src/Omt.cpp`).
- `win-x64/libomt.dll`, `win-x64/libvmx.dll`: copied next to obsmix.exe by the build.
- Linux: libomt (.NET Native AOT) and libvmx are built from source (libomt / libvmx repos); obsMix looks
  for `libomt.so` next to the program and then in the system library path.
