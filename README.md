# DirectX 11 Rendering Framework

Modular C++20 / Direct3D 11 framework: Application lifecycle, Win32 window modes, multi-monitor management, JSON settings, renderer (flip-model swap chain, MSAA, device-loss recovery), batched 2D drawing, DirectWrite/Direct2D glyph-atlas text, WIC textures, shaders, camera, WorldToScreen, animation, performance monitoring, logging, and an interactive demo.

## Build (Windows, Visual Studio 2022)

```
cmake -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
build\Release\DX11Demo.exe
build\Release\Tests.exe
```

Press **F1** in the demo for controls (monitor switching, window modes, fonts, VSync, MSAA, ...).

## Status

The platform-independent modules (math, color, JSON/settings, logger, timer, animation, projection) were compiled and their tests passed on macOS. The Win32/D3D11/D2D/DirectWrite code was only syntax-checked against MinGW-w64 headers; it has **not yet been compiled with MSVC or run**.
