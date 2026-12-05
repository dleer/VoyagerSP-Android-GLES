# etcpak

The ETC2 encoder files are from [etcpak](https://github.com/wolfpld/etcpak),
commit `3d716e1550023dc5ff8b602636af8b76584e0b66`. See `LICENSE.txt`;
the same license is included in the APK under `assets/licenses/etcpak.txt`.

The 32-bit selector assignment in `ProcessRGB.cpp` replaces an overflowing
signed shift with the equivalent direct assignment.
