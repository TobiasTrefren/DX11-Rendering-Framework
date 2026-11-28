// Application.h: lifecycle owner of every module.
//
// Initialization order (destruction is the exact reverse, enforced by the
// member declaration order below):
//   Logger -> COM -> Settings -> Monitors -> Window -> Renderer -> Shaders
//   -> Textures -> Fonts -> Draw -> Camera -> Performance -> Scene
//
// Runtime settings changes arrive through Settings subscriptions and are
// routed to exactly the module that owns the changed state (see
// OnSettingsChanged). Monitor switches follow the 8-step sequence documented
// in SwitchToMonitor().

#pragma once

#include "../Math/Camera.h"
#include "../Rendering/Draw.h"
#include "../Rendering/Font.h"
#include "../Rendering/Renderer.h"
#include "../Rendering/Shader.h"
#include "../Rendering/Texture.h"
#include "../Utilities/Performance.h"
#include "../Utilities/Timer.h"
#include "Monitor.h"
#include "Settings.h"
#include "Window.h"

#include <filesystem>
#include <memory>

namespace Gfx
{
    class Application;

    // Everything a scene may use. References stay valid for the scene's lifetime.
    struct AppContext
    {
        Gfx::Application& App;
        Gfx::Settings& Settings;
        Gfx::MonitorManager& Monitors;
        Gfx::Window& Window;
        Gfx::Renderer& Renderer;
        Gfx::ShaderManager& Shaders;
        Gfx::TextureManager& Textures;
        Gfx::FontManager& Fonts;
        Gfx::Draw& Draw;
        Gfx::Camera& Camera;
        Gfx::Performance& Performance;
        const Gfx::FrameTimer& Time;
        const std::filesystem::path& AssetDirectory;
    };

    // Implement this to put content into the application.
    class Scene
    {
    public:
        virtual ~Scene() = default;
        virtual bool OnInitialize(AppContext& ctx) = 0;
        virtual void OnUpdate(AppContext& ctx, float deltaSeconds) = 0;
        // Called between Renderer::BeginFrame/Clear and Draw::EndFrame.
        virtual void OnRender(AppContext& ctx) = 0;
        virtual void OnKey(AppContext& /*ctx*/, std::uint32_t /*virtualKey*/, bool /*down*/, bool /*repeat*/) {}
        virtual void OnMouseMove(AppContext& /*ctx*/, int /*x*/, int /*y*/) {}
        virtual void OnMouseWheel(AppContext& /*ctx*/, float /*delta*/) {}
        virtual void OnResize(AppContext& /*ctx*/, std::uint32_t /*width*/, std::uint32_t /*height*/) {}
        virtual void OnShutdown(AppContext& /*ctx*/) {}
    };

    class Application
    {
    public:
        explicit Application(std::unique_ptr<Scene> scene);
        ~Application();
        Application(const Application&) = delete;
        Application& operator=(const Application&) = delete;

        // Returns false on a fatal error (already logged and shown to the user).
        bool Initialize();
        // Runs the main loop until the window closes. Returns the process exit code.
        int Run();
        void Shutdown();
        void RequestExit() noexcept { m_exitRequested = true; }

        // Selects a monitor by list index (persists its stable Id via Settings).
        void SelectMonitor(int index);
        [[nodiscard]] const std::filesystem::path& GetBaseDirectory() const noexcept { return m_baseDirectory; }

    private:
        bool InitializeModules();
        void Frame();
        void OnSettingsChanged(const AppSettings& settings, SettingsChange changed);
        void ApplyWindowLayout(const AppSettings& settings);
        void SwitchToMonitor(const MonitorInfo& monitor);
        void OnWindowResized(std::uint32_t width, std::uint32_t height);
        void OnDisplayConfigurationChanged();
        void OnDpiChanged(std::uint32_t dpi, float scale);
        void ApplyCameraSettings(const CameraSettings& camera);
        void ApplyLoggingSettings(const LoggingSettings& logging);
        void ApplyPresentation(const RenderingSettings& rendering);
        [[nodiscard]] WindowDesc MakeWindowDesc(const AppSettings& settings) const;
        void FatalError(std::string_view message);

        std::filesystem::path m_baseDirectory;
        std::filesystem::path m_assetDirectory;
        std::unique_ptr<Scene> m_scene;

        // ---- Modules (declaration order == initialization order) ----
        bool m_comInitialized = false;
        std::unique_ptr<Settings> m_settings;
        std::unique_ptr<MonitorManager> m_monitors;
        std::unique_ptr<Window> m_window;
        std::unique_ptr<Renderer> m_renderer;
        std::unique_ptr<ShaderManager> m_shaders;
        std::unique_ptr<TextureManager> m_textures;
        std::unique_ptr<FontManager> m_fonts;
        std::unique_ptr<Draw> m_draw;
        std::unique_ptr<Camera> m_camera;
        std::unique_ptr<Performance> m_performance;
        std::unique_ptr<AppContext> m_context;

        FrameTimer m_frameTimer;
        FrameLimiter m_frameLimiter;
        Settings::ListenerId m_settingsListener = 0;
        bool m_initialized = false;
        bool m_sceneInitialized = false;
        bool m_exitRequested = false;
        int m_historySize = 0; // last applied performance.historySize
    };
}
