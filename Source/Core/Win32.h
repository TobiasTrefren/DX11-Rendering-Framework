// Win32.h: the only place the framework includes <windows.h>.
//
// It includes Windows with the lean settings, then removes the Win32 macros
// that clash with framework method names (Window::CreateWindow, Draw::DrawText,
// ...). Without this, `CreateWindow` would silently become `CreateWindowW` in
// some translation units and not others.
//
// Rule: include this header instead of <windows.h>, and always BEFORE any
// other Windows SDK header (d3d11.h, dwrite.h, ...). Those headers include
// <windows.h> themselves, and its include guard then keeps the macros undefined.
// Only headers that must expose Windows/D3D types (Renderer.h, Shader.h, ...)
// include it; Window.h/Monitor.h forward-declare their handles instead.

#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#undef CreateWindow
#undef DrawText
#undef CreateFont
#undef LoadImage
#undef GetMonitorInfo
