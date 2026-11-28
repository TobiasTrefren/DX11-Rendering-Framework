#include "Application.h"

#include "Logger.h"
#include "StringUtils.h"
#include "Win32.h"

#include <objbase.h>

#include <exception>

namespace Gfx
{
namespace
{
    std::filesystem::path ExecutableDirectory()
    {
        std::wstring buffer(MAX_PATH, L'\0');
        for (;;)
        {
            const DWORD len = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
            if (len == 0)
                return std::filesystem::current_path();
            if (len < buffer.size())
            {
                buffer.resize(len);
                return std::filesystem::path(buffer).parent_path();
            }
            buffer.resize(buffer.size() * 2); // long path
        }
    }

    [[nodiscard]] bool IsFullscreen(WindowMode mode) noexcept
    {
        return mode == WindowMode::BorderlessFullscreen || mode == WindowMode::ExclusiveFullscreen;
    }

    [[nodiscard]] FontDesc ToFontDesc(const FontSettings& f)
    {
        return { f.Family, f.Size, f.Weight, f.Italic, f.AntiAliasing };
    }
}

Application::Application(std::unique_ptr<Scene> scene) : m_scene(std::move(scene)) {}

Application::~Application() { Shutdown(); }

// ---- Initialization -----------------------------------------------------------

bool Application::Initialize()
{
    try
    {
        m_initialized = InitializeModules();
    }
    catch (const std::exception& e)
    {
        FatalError(std::format("Unexpected error during initialization: {}", e.what()));
        m_initialized = false;
    }
    if (!m_initialized)
        Shutdown();
    return m_initialized;
}

bool Application::InitializeModules()
{
    // 1. Logger: debugger output immediately; file settings come from Settings.
    m_baseDirectory  = ExecutableDirectory();
    m_assetDirectory = m_baseDirectory / "Assets";
    LoggerConfig log;
    log.FilePath = m_baseDirectory / "Logs" / "application.log";
    Logger::Configure(log);
    LOG_INFO("Starting from {}", m_baseDirectory.string());

    EnableDpiAwareness();

    // 2. COM (WIC and DirectWrite factories need it on this thread).
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    m_comInitialized = SUCCEEDED(com); // S_FALSE also needs a matching CoUninitialize
    if (FAILED(com) && com != RPC_E_CHANGED_MODE)
    {
        FatalError(std::format("COM initialization failed: {}", HResultToString(com)));
        return false;
    }

    // 3. Settings.
    m_settings = std::make_unique<Settings>(m_baseDirectory / "Config" / "settings.json");
    m_settings->LoadSettings();
    const AppSettings& s = m_settings->GetSettings();
    ApplyLoggingSettings(s.Logging);

    // 4. Monitors: validated selection with fallback to the primary display.
    m_monitors = std::make_unique<MonitorManager>();
    m_monitors->Refresh();
    bool fallback = false;
    const MonitorInfo& monitor = m_monitors->Resolve(s.Window.MonitorId, s.Window.MonitorIndex, &fallback);
    if (fallback)
        LOG_WARNING("Configured monitor (id \"{}\", index {}) is unavailable; using \"{}\"", s.Window.MonitorId,
                    s.Window.MonitorIndex, monitor.Name);

    // 5. Window.
    m_window = std::make_unique<Window>();
    WindowEvents& events = m_window->Events();
    events.OnResize = [this](std::uint32_t w, std::uint32_t h) { OnWindowResized(w, h); };
    events.OnDpiChanged = [this](std::uint32_t dpi, float scale) { OnDpiChanged(dpi, scale); };
    events.OnDisplayChange = [this] { OnDisplayConfigurationChanged(); };
    events.OnKey = [this](std::uint32_t vk, bool down, bool repeat) {
        // Alt+Enter: toggle between windowed and borderless fullscreen.
        if (down && !repeat && vk == VK_RETURN && (GetKeyState(VK_MENU) & 0x8000))
        {
            const WindowMode mode = m_settings->GetSettings().Window.Mode;
            m_settings->SetWindowMode(IsFullscreen(mode) ? WindowMode::Windowed : WindowMode::BorderlessFullscreen);
            return;
        }
        if (m_sceneInitialized) m_scene->OnKey(*m_context, vk, down, repeat);
    };
    events.OnMouseMove = [this](int x, int y) { if (m_sceneInitialized) m_scene->OnMouseMove(*m_context, x, y); };
    events.OnMouseWheel = [this](float d) { if (m_sceneInitialized) m_scene->OnMouseWheel(*m_context, d); };
    events.OnCloseRequested = [] { return true; };
    if (!m_window->CreateWindow(MakeWindowDesc(s), monitor))
    {
        FatalError("Could not create the application window.");
        return false;
    }

    // 6. Renderer (client size, not settings size: the window decides).
    m_renderer = std::make_unique<Renderer>();
    RendererDesc rd;
    rd.Window       = m_window->GetHandle();
    rd.Width        = static_cast<std::uint32_t>(std::max(m_window->GetWidth(), 1));
    rd.Height       = static_cast<std::uint32_t>(std::max(m_window->GetHeight(), 1));
    rd.VSync        = s.Rendering.VSync;
    rd.AllowTearing = s.Rendering.AllowTearing;
    rd.BufferCount  = static_cast<std::uint32_t>(s.Rendering.BufferCount);
    rd.AntiAliasing = s.Rendering.AntiAliasing;
    rd.MsaaSamples  = static_cast<std::uint32_t>(s.Rendering.MsaaSamples);
    rd.ClearColor   = s.Window.BackgroundColor;
    if (!m_renderer->Initialize(rd))
    {
        FatalError("Direct3D 11 initialization failed. A GPU or driver with Direct3D 11 support is required.");
        return false;
    }

    // 7. Resource managers and drawing.
    m_shaders  = std::make_unique<ShaderManager>(*m_renderer, m_assetDirectory / "Shaders");
    m_textures = std::make_unique<TextureManager>(*m_renderer, m_assetDirectory / "Textures");
    if (!m_textures->Initialize())
    {
        FatalError("Texture system (Windows Imaging Component) initialization failed.");
        return false;
    }
    m_fonts = std::make_unique<FontManager>(*m_renderer);
    if (!m_fonts->Initialize(m_window->GetDpiScale()))
    {
        FatalError("Font system (DirectWrite/Direct2D) initialization failed.");
        return false;
    }
    m_fonts->LoadFontDirectory(m_assetDirectory / "Fonts");
    m_fonts->SetDefaultFont(ToFontDesc(s.Font));

    m_draw = std::make_unique<Draw>(*m_renderer, *m_shaders, *m_textures, *m_fonts);
    if (!m_draw->Initialize())
    {
        FatalError(std::format("2D drawing initialization failed. Check that shaders exist in \"{}\".",
                               (m_assetDirectory / "Shaders").string()));
        return false;
    }
    m_draw->SetDpiScale(m_window->GetDpiScale());

    // 8. Camera and diagnostics.
    m_camera = std::make_unique<Camera>();
    ApplyCameraSettings(s.Camera);
    m_camera->SetViewport(m_renderer->GetFullViewport());

    m_historySize = s.Performance.HistorySize;
    m_performance = std::make_unique<Performance>(*m_renderer, m_historySize);
    if (!m_performance->Initialize())
        LOG_WARNING("GPU timing is unavailable");

    ApplyPresentation(s.Rendering);
    m_settingsListener = m_settings->Subscribe(SettingsChange::All,
                                               [this](const AppSettings& as, SettingsChange c) { OnSettingsChanged(as, c); });

    // 9. Scene.
    m_context = std::make_unique<AppContext>(AppContext{ *this, *m_settings, *m_monitors, *m_window, *m_renderer, *m_shaders,
                                                         *m_textures, *m_fonts, *m_draw, *m_camera, *m_performance,
                                                         m_frameTimer, m_assetDirectory });
    if (m_scene)
    {
        if (!m_scene->OnInitialize(*m_context))
        {
            FatalError("The scene failed to initialize (see the log for details).");
            return false;
        }
        m_sceneInitialized = true;
    }

    m_window->Show();
    if (s.Window.Mode == WindowMode::ExclusiveFullscreen)
        SwitchToMonitor(monitor); // performs the DXGI transition now that the window is visible
    m_frameTimer.Reset();
    LOG_INFO("Initialization complete");
    return true;
}

// ---- Main loop ----------------------------------------------------------------

int Application::Run()
{
    if (!m_initialized)
        return 1;
    try
    {
        while (!m_exitRequested && m_window->ProcessMessages())
        {
            if (m_window->IsMinimized())
            {
                // Nothing is visible: sleep until a message arrives instead of spinning.
                m_window->WaitForMessages();
                m_frameTimer.Tick(); // don't feed the minimized time into animations
                continue;
            }
            Frame();
        }
    }
    catch (const std::exception& e)
    {
        FatalError(std::format("Unexpected error: {}", e.what()));
        return 1;
    }
    LOG_INFO("Main loop finished");
    return 0;
}

void Application::Frame()
{
    const float dt = m_frameTimer.Tick();
    if (m_sceneInitialized)
        m_scene->OnUpdate(*m_context, dt);

    if (!m_renderer->BeginFrame())
        return; // device lost and not yet recovered, or zero-size target

    m_performance->BeginFrame(dt, m_frameTimer.UnclampedDeltaSeconds());
    m_renderer->Clear();
    m_draw->BeginFrame();

    if (m_sceneInitialized)
        m_scene->OnRender(*m_context);

    const PerformanceSettings& perf = m_settings->GetSettings().Performance;
    if (perf.ShowFPS || perf.ShowFrameTime || perf.ShowStatistics)
    {
        OverlayOptions options;
        options.ShowFps = perf.ShowFPS;
        options.ShowFrameTime = perf.ShowFrameTime;
        options.ShowStatistics = perf.ShowStatistics;
        options.ShowGraph = perf.ShowFrameTime;
        const float margin = m_draw->Dip(12.0f);
        m_performance->DrawOverlay(*m_draw, { m_draw->GetScreenSize().x - m_draw->Dip(300.0f) - margin, margin }, options);
    }

    m_draw->EndFrame();
    m_performance->EndFrame();
    m_renderer->EndFrame();

    const RenderingSettings& r = m_settings->GetSettings().Rendering;
    if (!r.VSync && r.TargetFPS > 0)
        m_frameLimiter.Wait();
}

// ---- Shutdown -----------------------------------------------------------------

void Application::Shutdown()
{
    if (m_sceneInitialized && m_context)
        m_scene->OnShutdown(*m_context);
    m_sceneInitialized = false;
    m_scene.reset();

    if (m_settings && m_settingsListener)
        m_settings->Unsubscribe(m_settingsListener);
    m_settingsListener = 0;

    // Reverse initialization order.
    m_context.reset();
    m_performance.reset();
    m_camera.reset();
    m_draw.reset();
    m_fonts.reset();
    m_textures.reset();
    m_shaders.reset();
    if (m_renderer)
        m_renderer->Shutdown(); // leaves exclusive fullscreen before the window goes away
    m_renderer.reset();
    m_window.reset();
    m_monitors.reset();
    m_settings.reset();

    if (m_comInitialized)
        CoUninitialize();
    m_comInitialized = false;

    if (m_initialized)
        LOG_INFO("Shutdown complete");
    m_initialized = false;
    Logger::Shutdown();
}

// ---- Settings routing -----------------------------------------------------------

void Application::OnSettingsChanged(const AppSettings& s, SettingsChange changed)
{
    auto has = [changed](SettingsChange bit) { return Any(changed & bit); };

    if (has(SettingsChange::Logging))
        ApplyLoggingSettings(s.Logging);
    if (has(SettingsChange::WindowTitle))
        m_window->SetTitle(s.Window.Title);
    if (has(SettingsChange::BackgroundColor))
    {
        m_window->SetBackgroundColor(s.Window.BackgroundColor);
        m_renderer->SetClearColor(s.Window.BackgroundColor);
    }
    if (has(SettingsChange::SwapChain))
    {
        m_renderer->SetSwapChainOptions(static_cast<std::uint32_t>(s.Rendering.BufferCount), s.Rendering.AllowTearing);
        if (s.Window.Mode == WindowMode::ExclusiveFullscreen && !has(SettingsChange::WindowLayout))
            ApplyWindowLayout(s); // re-enter exclusive mode on the new swap chain
    }
    if (has(SettingsChange::WindowLayout))
        ApplyWindowLayout(s);
    if (has(SettingsChange::AntiAliasing))
        m_renderer->SetAntiAliasing(s.Rendering.AntiAliasing, static_cast<std::uint32_t>(s.Rendering.MsaaSamples));
    if (has(SettingsChange::Presentation))
        ApplyPresentation(s.Rendering);
    if (has(SettingsChange::Font))
        m_fonts->SetDefaultFont(ToFontDesc(s.Font));
    if (has(SettingsChange::Camera))
        ApplyCameraSettings(s.Camera);
    if (has(SettingsChange::Performance) && s.Performance.HistorySize != m_historySize)
    {
        m_historySize = s.Performance.HistorySize;
        m_performance->SetHistorySize(m_historySize);
    }
}

void Application::ApplyWindowLayout(const AppSettings& settings)
{
    bool fallback = false;
    const MonitorInfo& monitor = m_monitors->Resolve(settings.Window.MonitorId, settings.Window.MonitorIndex, &fallback);
    if (fallback)
        LOG_WARNING("Requested monitor unavailable; falling back to \"{}\"", monitor.Name);
    SwitchToMonitor(monitor);
}

// Moves the application to `monitor` using the current settings' mode/size.
void Application::SwitchToMonitor(const MonitorInfo& monitor)
{
    const AppSettings& s = m_settings->GetSettings();

    // Exclusive fullscreen must be left before the window can move/resize.
    if (m_renderer->IsExclusiveFullscreen())
        m_renderer->SetExclusiveFullscreen(false);

    // 1-3. New bounds -> reposition + resize the window (one SetWindowPos).
    m_window->ApplyLayout(MakeWindowDesc(s), monitor);

    // 4-7. Swap chain, size-dependent targets, viewport and camera aspect.
    //      (WM_SIZE normally did this already; this covers same-size moves.)
    OnWindowResized(static_cast<std::uint32_t>(m_window->GetWidth()), static_cast<std::uint32_t>(m_window->GetHeight()));

    if (s.Window.Mode == WindowMode::ExclusiveFullscreen)
    {
        const bool native = s.Window.UseNativeResolution;
        const auto w = native ? monitor.Width : static_cast<std::uint32_t>(s.Window.Width);
        const auto h = native ? monitor.Height : static_cast<std::uint32_t>(s.Window.Height);
        if (!m_renderer->SetExclusiveFullscreen(true, monitor.Handle, w, h, native ? monitor.RefreshRate : 0))
            LOG_WARNING("Exclusive fullscreen not available; continuing in borderless fullscreen");
        OnWindowResized(m_renderer->GetWidth(), m_renderer->GetHeight());
    }

    // 8. DPI-dependent resources (fonts, layout scale).
    if (monitor.DpiScale != m_draw->GetDpiScale())
        OnDpiChanged(monitor.Dpi, monitor.DpiScale);

    LOG_INFO("Display: \"{}\" {} {}x{}", monitor.Name, ToString(s.Window.Mode), m_renderer->GetWidth(), m_renderer->GetHeight());
}

void Application::OnWindowResized(std::uint32_t width, std::uint32_t height)
{
    if (!m_renderer || width == 0 || height == 0)
        return;
    m_renderer->Resize(width, height);
    if (m_camera)
        m_camera->SetViewport(m_renderer->GetFullViewport());
    if (m_sceneInitialized)
        m_scene->OnResize(*m_context, m_renderer->GetWidth(), m_renderer->GetHeight());
}

void Application::OnDisplayConfigurationChanged()
{
    if (!m_monitors || !m_window)
        return;
    const MonitorChanges changes = m_monitors->Refresh();
    for (const std::string& id : changes.Removed)
        LOG_WARNING("Monitor disconnected: {}", id);

    const AppSettings& s = m_settings->GetSettings();
    bool fallback = false;
    const MonitorInfo& target = m_monitors->Resolve(s.Window.MonitorId, s.Window.MonitorIndex, &fallback);
    const MonitorInfo& current = m_window->GetMonitor();
    // Re-fit when monitors came/went, or the active monitor's geometry/DPI changed.
    if (changes.Any() || target.Id != current.Id || !(target.Bounds == current.Bounds) || target.Dpi != current.Dpi)
        SwitchToMonitor(target);
}

void Application::OnDpiChanged(std::uint32_t dpi, float scale)
{
    if (m_fonts) m_fonts->SetDpiScale(scale);
    if (m_draw) m_draw->SetDpiScale(scale);
    LOG_INFO("DPI changed to {} ({}%)", dpi, static_cast<int>(scale * 100.0f + 0.5f));
    // Fullscreen windows must keep covering their monitor exactly.
    if (m_window && IsFullscreen(m_window->GetWindowMode()) && m_monitors)
        OnDisplayConfigurationChanged();
}

void Application::ApplyCameraSettings(const CameraSettings& c)
{
    m_camera->SetProjectionType(c.Projection);
    m_camera->SetFieldOfView(c.FieldOfView);
    m_camera->SetClipPlanes(c.NearPlane, c.FarPlane);
    m_camera->SetOrthographicHeight(c.OrthographicHeight);
}

void Application::ApplyLoggingSettings(const LoggingSettings& l)
{
    LoggerConfig config = Logger::GetConfig();
    config.Enabled = l.Enabled;
    config.Level = l.Level;
    config.WriteToFile = l.WriteToFile;
    Logger::Configure(config);
}

void Application::ApplyPresentation(const RenderingSettings& r)
{
    m_renderer->SetVSync(r.VSync);
    m_frameLimiter.SetTargetFPS(r.VSync ? 0 : r.TargetFPS);
}

WindowDesc Application::MakeWindowDesc(const AppSettings& s) const
{
    WindowDesc d;
    d.Title = s.Window.Title;
    d.Mode = s.Window.Mode;
    d.Width = s.Window.Width;
    d.Height = s.Window.Height;
    d.PositionX = s.Window.PositionX;
    d.PositionY = s.Window.PositionY;
    d.UseNativeResolution = s.Window.UseNativeResolution;
    d.Background = s.Window.BackgroundColor;
    return d;
}

void Application::SelectMonitor(int index)
{
    if (const MonitorInfo* m = m_monitors ? m_monitors->GetMonitor(index) : nullptr)
        m_settings->SetMonitor(index, m->Id);
}

void Application::FatalError(std::string_view message)
{
    LOG_CRITICAL("{}", message);
    Logger::Flush();
    const std::wstring text = Utf8ToWide(message);
    MessageBoxW(m_window ? m_window->GetHandle() : nullptr, text.c_str(), L"DirectX Application", MB_OK | MB_ICONERROR);
}
}
