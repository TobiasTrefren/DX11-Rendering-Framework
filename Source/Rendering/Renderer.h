// Renderer.h: central Direct3D 11 device, swap chain and pipeline-state owner.
//
// Responsibilities
//   * Device/context creation (BGRA support for Direct2D interop, debug layer
//     in debug builds when installed), optional WARP for headless tests.
//   * DXGI flip-model swap chain (FLIP_DISCARD, B8G8R8A8_UNORM): tearing
//     support, buffer count, resize, exclusive fullscreen transitions.
//   * Render targets: MSAA color target (resolved into the back buffer in
//     EndFrame) + depth buffer, recreated on resize/AA changes.
//   * Cached pipeline state: blend/rasterizer/sampler/depth objects are created
//     once, and Set*() calls skip redundant D3D calls.
//   * Buffer helpers (vertex/index/constant), draw-call statistics.
//   * Device removal: detected at Present/BeginFrame. Everything is recreated
//     and registered IDeviceListener objects rebuild their GPU resources.
//
// Frame flow:  BeginFrame() -> Clear() -> ...draws... -> EndFrame()
//              EndFrame() = resolve MSAA + Present().

#pragma once

#include "../Core/Win32.h"

#include <d3d11_1.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include "../Math/Math.h"
#include "Color.h"

#include <cstdint>
#include <vector>

namespace Gfx
{
    using Microsoft::WRL::ComPtr;
    class Renderer;
    class ShaderProgram;

    // Implemented by modules owning GPU resources (Draw, Font, Texture, ...).
    class IDeviceListener
    {
    public:
        virtual ~IDeviceListener() = default;
        // The device is gone: release every D3D/D2D object (do not call D3D).
        virtual void OnDeviceLost() = 0;
        // A new device exists: recreate resources. Return false on failure.
        virtual bool OnDeviceRestored(Renderer& renderer) = 0;
    };

    enum class BlendMode : std::uint8_t
    {
        Opaque,          // no blending
        Premultiplied,   // src + dst * (1 - srcA): the framework's default
        Additive,        // src + dst
        StraightAlpha,   // srcA * src + (1 - srcA) * dst (non-premultiplied sources)
        Count
    };
    enum class RasterizerMode : std::uint8_t { CullNone, CullBack, CullNoneScissor, Wireframe, Count };
    enum class SamplerMode : std::uint8_t { PointClamp, LinearClamp, LinearWrap, AnisotropicClamp, Count };
    enum class DepthMode : std::uint8_t { Disabled, ReadWrite, ReadOnly, Count };

    struct FrameStatistics
    {
        std::uint32_t DrawCalls = 0;
        std::uint64_t Vertices  = 0;  // vertices (or indices) submitted
        std::uint32_t StateChanges = 0;
    };

    struct RendererDesc
    {
        HWND Window = nullptr;          // nullptr => offscreen (tests)
        std::uint32_t Width = 1280, Height = 720;
        bool VSync = false;
        bool AllowTearing = true;
        std::uint32_t BufferCount = 2;
        bool AntiAliasing = true;
        std::uint32_t MsaaSamples = 4;
        Color ClearColor = Colors::Black;
        bool CreateDepthBuffer = true;
        bool UseWarp = false;            // software rasterizer (tests/CI)
#if defined(_DEBUG)
        bool DebugLayer = true;
#else
        bool DebugLayer = false;
#endif
    };

    class Renderer
    {
    public:
        static constexpr DXGI_FORMAT kBackBufferFormat = DXGI_FORMAT_B8G8R8A8_UNORM; // Direct2D-compatible
        static constexpr DXGI_FORMAT kDepthFormat      = DXGI_FORMAT_D24_UNORM_S8_UINT;

        Renderer() = default;
        ~Renderer();
        Renderer(const Renderer&) = delete;
        Renderer& operator=(const Renderer&) = delete;

        bool Initialize(const RendererDesc& desc);
        void Shutdown();
        [[nodiscard]] bool IsInitialized() const noexcept { return m_device != nullptr; }

        // ---- Frame ----------------------------------------------------------
        // Binds the frame's render target and the full viewport. Returns false
        // when nothing should be rendered (minimized, or device recovery failed).
        bool BeginFrame();
        void Clear(const Color& color);
        void Clear(); // uses the clear color
        void ClearDepth(float depth = 1.0f);
        // Resolves MSAA into the back buffer and presents.
        void EndFrame();
        // Presents the back buffer (EndFrame calls this). Handles device removal.
        bool Present();

        // ---- Size, presentation, quality ------------------------------------
        bool Resize(std::uint32_t width, std::uint32_t height);
        void SetVSync(bool enabled) noexcept { m_desc.VSync = enabled; }
        [[nodiscard]] bool GetVSync() const noexcept { return m_desc.VSync; }
        // Tearing and buffer count are swap-chain creation flags; changing them
        // recreates the swap chain (size-dependent resources only).
        bool SetSwapChainOptions(std::uint32_t bufferCount, bool allowTearing);
        bool SetAntiAliasing(bool enabled, std::uint32_t samples);
        void SetClearColor(const Color& color) noexcept { m_desc.ClearColor = color; }
        [[nodiscard]] const Color& GetClearColor() const noexcept { return m_desc.ClearColor; }

        // Exclusive fullscreen on the output that shows `monitor` at the given
        // mode (0 = keep current). Returns false if unsupported (e.g. the output
        // belongs to another adapter), in which case the caller should fall back
        // to borderless fullscreen.
        bool SetExclusiveFullscreen(bool enable, HMONITOR monitor = nullptr, std::uint32_t width = 0,
                                    std::uint32_t height = 0, std::uint32_t refreshHz = 0);
        [[nodiscard]] bool IsExclusiveFullscreen() const noexcept { return m_exclusiveFullscreen; }
        [[nodiscard]] bool IsTearingSupported() const noexcept { return m_tearingSupported; }

        [[nodiscard]] std::uint32_t GetWidth() const noexcept { return m_width; }
        [[nodiscard]] std::uint32_t GetHeight() const noexcept { return m_height; }
        [[nodiscard]] std::uint32_t GetMsaaSamples() const noexcept { return m_msaaSamples; }

        // ---- Viewport -------------------------------------------------------
        void SetViewport(const Viewport& viewport);
        [[nodiscard]] const Viewport& GetViewport() const noexcept { return m_viewport; }
        [[nodiscard]] Viewport GetFullViewport() const noexcept;

        // ---- Access ---------------------------------------------------------
        [[nodiscard]] ID3D11Device1* GetDevice() const noexcept { return m_device.Get(); }
        [[nodiscard]] ID3D11DeviceContext1* GetContext() const noexcept { return m_context.Get(); }
        [[nodiscard]] IDXGISwapChain1* GetSwapChain() const noexcept { return m_swapChain.Get(); }
        [[nodiscard]] ID3D11RenderTargetView* GetRenderTargetView() const noexcept;
        [[nodiscard]] ID3D11Texture2D* GetBackBuffer() const noexcept { return m_backBuffer.Get(); }

        // ---- Buffers --------------------------------------------------------
        [[nodiscard]] ComPtr<ID3D11Buffer> CreateVertexBuffer(const void* data, std::uint32_t stride,
                                                              std::uint32_t count, bool dynamic) const;
        [[nodiscard]] ComPtr<ID3D11Buffer> CreateIndexBuffer(const std::uint32_t* data, std::uint32_t count,
                                                             bool dynamic) const;
        [[nodiscard]] ComPtr<ID3D11Buffer> CreateConstantBuffer(std::uint32_t sizeBytes) const;
        // Dynamic buffers: Map(WRITE_DISCARD). Default buffers: UpdateSubresource.
        bool UpdateBuffer(ID3D11Buffer* buffer, const void* data, std::uint32_t sizeBytes) const;

        // ---- Cached pipeline state -----------------------------------------
        void SetBlendMode(BlendMode mode);
        void SetRasterizerMode(RasterizerMode mode);
        void SetDepthMode(DepthMode mode);
        void SetSampler(std::uint32_t slot, SamplerMode mode);
        void SetShader(const ShaderProgram* program);
        void SetTopology(D3D11_PRIMITIVE_TOPOLOGY topology);
        void SetVertexBuffer(ID3D11Buffer* buffer, std::uint32_t stride, std::uint32_t offset = 0);
        void SetIndexBuffer(ID3D11Buffer* buffer, DXGI_FORMAT format = DXGI_FORMAT_R32_UINT);
        void SetTexture(std::uint32_t slot, ID3D11ShaderResourceView* srv);
        void SetConstantBuffer(std::uint32_t slot, ID3D11Buffer* buffer, bool vertexStage = true, bool pixelStage = true);
        // Pixel rectangle; clamped to the render target. Used with CullNoneScissor.
        void SetScissor(const Rect& rect);
        // Call after code outside the Renderer (e.g. Direct2D) used the context.
        void InvalidateStateCache() noexcept;

        // ---- Draw -----------------------------------------------------------
        void Draw(std::uint32_t vertexCount, std::uint32_t startVertex = 0);
        void DrawIndexed(std::uint32_t indexCount, std::uint32_t startIndex = 0, std::int32_t baseVertex = 0);

        // Statistics of the last completed frame and the frame in progress.
        [[nodiscard]] const FrameStatistics& GetLastFrameStatistics() const noexcept { return m_lastStats; }
        [[nodiscard]] const FrameStatistics& GetCurrentFrameStatistics() const noexcept { return m_stats; }

        // ---- Device loss ----------------------------------------------------
        void AddDeviceListener(IDeviceListener* listener);
        void RemoveDeviceListener(IDeviceListener* listener);
        [[nodiscard]] bool IsDeviceLost() const noexcept { return m_deviceLost; }
        // Recreates the device and notifies listeners. Called automatically.
        bool RecoverDevice();

        // Copies the resolved frame to CPU memory as BGRA8 rows (tests/screenshots).
        bool ReadBackBuffer(std::vector<std::uint32_t>& pixelsBGRA);

    private:
        bool CreateDevice();
        bool CreateSwapChain();
        bool CreateSizeDependentResources();
        void ReleaseSizeDependentResources();
        bool CreateStateObjects();
        void ReleaseDevice();
        void HandlePresentResult(HRESULT hr);
        [[nodiscard]] UINT SwapChainFlags() const noexcept;

        RendererDesc m_desc;
        std::uint32_t m_width = 0, m_height = 0;
        std::uint32_t m_msaaSamples = 1;
        bool m_tearingSupported = false;
        bool m_exclusiveFullscreen = false;
        bool m_deviceLost = false;
        bool m_frameActive = false;

        ComPtr<ID3D11Device1> m_device;
        ComPtr<ID3D11DeviceContext1> m_context;
        ComPtr<IDXGIFactory2> m_factory;
        ComPtr<IDXGISwapChain1> m_swapChain;
        ComPtr<ID3D11Texture2D> m_backBuffer;
        ComPtr<ID3D11RenderTargetView> m_backBufferRTV;
        ComPtr<ID3D11Texture2D> m_msaaTarget;
        ComPtr<ID3D11RenderTargetView> m_msaaRTV;
        ComPtr<ID3D11Texture2D> m_depthBuffer;
        ComPtr<ID3D11DepthStencilView> m_depthDSV;

        ComPtr<ID3D11BlendState> m_blendStates[static_cast<int>(BlendMode::Count)];
        ComPtr<ID3D11RasterizerState> m_rasterizerStates[static_cast<int>(RasterizerMode::Count)];
        ComPtr<ID3D11SamplerState> m_samplerStates[static_cast<int>(SamplerMode::Count)];
        ComPtr<ID3D11DepthStencilState> m_depthStates[static_cast<int>(DepthMode::Count)];

        // State cache (raw pointers: identities only, never dereferenced).
        static constexpr std::uint32_t kMaxCachedSlots = 8;
        struct StateCache
        {
            int Blend = -1, Rasterizer = -1, Depth = -1;
            int Samplers[kMaxCachedSlots] = { -1, -1, -1, -1, -1, -1, -1, -1 };
            const void* Shader = nullptr;
            int Topology = -1;
            const void* VertexBuffer = nullptr;
            std::uint32_t VertexStride = 0, VertexOffset = 0;
            const void* IndexBuffer = nullptr;
            const void* Textures[kMaxCachedSlots] = {};
            const void* VSConstants[kMaxCachedSlots] = {};
            const void* PSConstants[kMaxCachedSlots] = {};
            D3D11_RECT Scissor{ -1, -1, -1, -1 };
        } m_cache;

        Viewport m_viewport;
        FrameStatistics m_stats, m_lastStats;
        std::vector<IDeviceListener*> m_listeners;
    };
}
