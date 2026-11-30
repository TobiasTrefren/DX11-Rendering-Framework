# NULLFACE Renderer

A small native C++20 DirectX 11 application: a Win32 window, a renderer with basic drawing primitives and text, a lightweight object list, and the animated NULLFACE logo, all on a black background.

## Files

| File | Purpose |
|---|---|
| `Project/Main.cpp` | Startup, demo content, keyboard controls, render loop, cleanup |
| `Project/Window.h/.cpp` | Win32 window, monitor detection/switching, borderless fullscreen / windowed, DPI, resize |
| `Project/Draw.h/.cpp` | D3D11 device + flip-model swap chain; Direct2D/DirectWrite drawing (shapes, text, images, custom fonts) |
| `Project/Objects.h/.cpp` | Add / find / update / remove / hide drawable objects; `DrawObjects()` |
| `Project/Settings.h` | All preferences in one struct (monitor, fullscreen, size, VSync, FPS limit, colors, font, logo) |
| `Project/Logo.h/.cpp` | Animated NULLFACE logo: the nullface.dev home page hero (vector data, timings and easing embedded) |

There are no shader or asset files. Direct2D draws on the Direct3D 11 swap chain, so no custom shaders are needed, and the logo is embedded vector geometry. The build produces a single `.exe` (static CRT). An optional `.ttf`/`.otf` placed next to the exe or in a `Fonts` folder is loaded at startup.

## Build

Open `Nullface.sln` in Visual Studio 2022 (Desktop development with C++, Windows 10/11 SDK), pick **Debug|x64** or **Release|x64**, and build. The output goes to `bin\Debug\` or `bin\Release\`.

From a Developer Command Prompt:
```
msbuild Nullface.sln /p:Configuration=Release /p:Platform=x64
```

## Using it

```cpp
g_settings.monitorIndex = 1;      // any Settings field...
g_settings.fullscreen = false;
ApplySettings();                  // ...then apply (window and font changes)

ObjectId id = g_objects.Add({ .type = ObjectType::FilledCircle, .x = 100, .y = 100, .radius = 20,
                              .color = Color::Hex(0x00B4FF, 0.8f) });
g_objects.Find(id)->x += 5;       // update
g_objects.SetVisible(id, false);  // hide
g_objects.Remove(id);
```

The logo and its glitch are plain `Settings` fields too, read every frame (no `ApplySettings()` needed):

```cpp
g_settings.logoWidth = g_settings.logoHeight = 320;  // size (DIPs); logoX / logoY / logoCentered place it
g_settings.logoGlitchSize = 8;                       // how far the glitch slices jump (DIPs)
g_settings.logoGlitchInterval = 3;                   // seconds between glitches
g_settings.logoGlitch = false;                       // or switch the glitch off
g_settings.logoTilt = true;                          // lean towards the mouse cursor, as on the site
```

Drawing directly in the render loop: `g_draw.FillRoundedRect(x, y, w, h, radius, color)`, `g_draw.Text(L"Hi", x, y, color, { .family = L"Consolas", .size = 24, .weight = 700 })`, and so on. All coordinates are DIPs.

## Demo controls

F11 fullscreen/windowed · M next monitor · V VSync · L logo on/off · Space replay logo · Up/Down logo size · G glitch on/off · [ ] glitch size · T mouse tilt · F font family · +/- font size · B bold · Esc quit

## Status

The code was syntax-checked against Windows SDK–equivalent (MinGW-w64) headers. It has not yet been compiled with MSVC or run.
