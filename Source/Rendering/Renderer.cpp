#include "Renderer.h"

#include "../Core/Logger.h"
#include "../Core/StringUtils.h"
#include "Shader.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>

#if defined(_MSC_VER)
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#endif

namespace Gfx
{
namespace
{
    [[nodiscard]] bool IsDeviceRemovedCode(HRESULT hr) noexcept
    {
        return hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET || hr == DXGI_ERROR_DEVICE_HUNG ||
               hr == DXGI_ERROR_DRIVER_INTERNAL_ERROR;
    }

    [[nodiscard]] D3D11_VIEWPORT ToD3D(const Viewport& v) noexcept
    {
        return { v.TopLeftX, v.TopLeftY, v.Width, v.Height, v.MinDepth, v.MaxDepth };
    }
}

Renderer::~Renderer() { Shutdown(); }

// ---- Lifetime ---------------------------------------------------------------

bool Renderer::Initialize(const RendererDesc& desc)
{
    if (IsInitialized())
        Shutdown();

    m_desc        = desc;
    m_desc.BufferCount = std::clamp(desc.BufferCount, 2u, 4u);
    m_width       = std::max(desc.Width, 1u);
    m_height      = std::max(desc.Height, 1u);
    m_deviceLost  = false;

    if (!CreateDevice() || !CreateStateObjects() || !CreateSwapChain() || !CreateSizeDependentResources())
    {
        LOG_CRITICAL("Renderer initialization failed");
        ReleaseDevice();
        return false;
    }
    LOG_INFO("Renderer ready: {}x{}, {} buffers, MSAA x{}, tearing {}, vsync {}", m_width, m_height,
             m_desc.BufferCount, m_msaaSamples, m_tearingSupported ? "supported" : "unsupported",
             m_desc.VSync ? "on" : "off");
    return true;
}

void Renderer::Shutdown()
{
    if (m_swapChain && m_exclusiveFullscreen)
        m_swapChain->SetFullscreenState(FALSE, nullptr); // DXGI requires leaving fullscreen before release
    m_exclusiveFullscreen = false;
    ReleaseDevice();
}

bool Renderer::CreateDevice()
{
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT; // required for Direct2D interop
    if (m_desc.DebugLayer)
        flags |= D3D11_CREATE_DEVICE_DEBUG;

    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    D3D_FEATURE_LEVEL level{};

    auto create = [&](D3D_DRIVER_TYPE driver, UINT createFlags) {
        HRESULT hr = D3D11CreateDevice(nullptr, driver, nullptr, createFlags, levels, static_cast<UINT>(std::size(levels)),
                                       D3D11_SDK_VERSION, &device, &level, &context);
        if (hr == E_INVALIDARG) // runtime without 11.1 support
            hr = D3D11CreateDevice(nullptr, driver, nullptr, createFlags, levels + 1, 1, D3D11_SDK_VERSION,
                                   &device, &level, &context);
        return hr;
    };

    const D3D_DRIVER_TYPE driver = m_desc.UseWarp ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE;
    HRESULT hr = create(driver, flags);
    if (FAILED(hr) && (flags & D3D11_CREATE_DEVICE_DEBUG))
    {
        LOG_WARNING("D3D11 debug layer unavailable (install Graphics Tools); continuing without it");
        flags &= ~static_cast<UINT>(D3D11_CREATE_DEVICE_DEBUG);
        hr = create(driver, flags);
    }
    if (FAILED(hr) && driver == D3D_DRIVER_TYPE_HARDWARE)
    {
        LOG_WARNING("No hardware D3D11 device ({}); falling back to WARP", HResultToString(hr));
        hr = create(D3D_DRIVER_TYPE_WARP, flags);
    }
    if (GFX_FAILED(hr, "D3D11CreateDevice"))
        return false;
    if (GFX_FAILED(device.As(&m_device), "Query ID3D11Device1") || GFX_FAILED(context.As(&m_context), "Query ID3D11DeviceContext1"))
        return false;

#if defined(_DEBUG)
    if (flags & D3D11_CREATE_DEVICE_DEBUG)
    {
        ComPtr<ID3D11InfoQueue> info;
        if (SUCCEEDED(m_device.As(&info)))
        {
            info->SetBreakOnSeverity(D3D11_MESSAGE_SEVERITY_CORRUPTION, TRUE);
            info->SetBreakOnSeverity(D3D11_MESSAGE_SEVERITY_ERROR, TRUE);
        }
    }
#endif

    // The factory that created the device's adapter must create the swap chain.
    ComPtr<IDXGIDevice> dxgiDevice;
    ComPtr<IDXGIAdapter> adapter;
    if (GFX_FAILED(m_device.As(&dxgiDevice), "Query IDXGIDevice") || GFX_FAILED(dxgiDevice->GetAdapter(&adapter), "GetAdapter") ||
        GFX_FAILED(adapter->GetParent(IID_PPV_ARGS(&m_factory)), "Get IDXGIFactory2"))
        return false;

    DXGI_ADAPTER_DESC adapterDesc{};
    adapter->GetDesc(&adapterDesc);
    LOG_INFO("GPU: {} ({} MB dedicated), feature level {}.{}", WideToUtf8(adapterDesc.Description),
             adapterDesc.DedicatedVideoMemory / (1024 * 1024), (level >> 12) & 0xF, (level >> 8) & 0xF);

    // Tearing (variable refresh rate / uncapped present) needs DXGI 1.5.
    m_tearingSupported = false;
    ComPtr<IDXGIFactory5> factory5;
    if (SUCCEEDED(m_factory.As(&factory5)))
    {
        BOOL allow = FALSE;
        if (SUCCEEDED(factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allow, sizeof(allow))))
            m_tearingSupported = allow == TRUE;
    }
    InvalidateStateCache();
    return true;
}

UINT Renderer::SwapChainFlags() const noexcept
{
    UINT flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    if (m_tearingSupported && m_desc.AllowTearing)
        flags |= DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
    return flags;
}

bool Renderer::CreateSwapChain()
{
    if (!m_desc.Window)
        return true; // offscreen: the back buffer is a plain texture (see CreateSizeDependentResources)

    DXGI_SWAP_CHAIN_DESC1 sd{};
    sd.Width       = m_width;
    sd.Height      = m_height;
    sd.Format      = kBackBufferFormat;
    sd.SampleDesc  = { 1, 0 };                 // flip model: never multisampled (MSAA target is separate)
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = m_desc.BufferCount;
    sd.Scaling     = DXGI_SCALING_STRETCH;
    sd.SwapEffect  = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    sd.AlphaMode   = DXGI_ALPHA_MODE_IGNORE;
    sd.Flags       = SwapChainFlags();

    DXGI_SWAP_CHAIN_FULLSCREEN_DESC fs{};
    fs.Windowed = TRUE; // fullscreen transitions happen later via SetFullscreenState

    HRESULT hr = m_factory->CreateSwapChainForHwnd(m_device.Get(), m_desc.Window, &sd, &fs, nullptr, &m_swapChain);
    if (FAILED(hr))
    {
        // FLIP_DISCARD needs Windows 10; FLIP_SEQUENTIAL works on 8.1.
        sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        sd.Flags &= ~static_cast<UINT>(DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING);
        m_tearingSupported = false;
        hr = m_factory->CreateSwapChainForHwnd(m_device.Get(), m_desc.Window, &sd, &fs, nullptr, &m_swapChain);
    }
    if (GFX_FAILED(hr, "CreateSwapChainForHwnd"))
        return false;

    // The application manages fullscreen itself (Settings/Window modes), so
    // disable DXGI's Alt+Enter. Window-change monitoring stays on: DXGI needs
    // it to leave exclusive fullscreen cleanly on Alt+Tab.
    m_factory->MakeWindowAssociation(m_desc.Window, DXGI_MWA_NO_ALT_ENTER);
    return true;
}

bool Renderer::CreateSizeDependentResources()
{
    if (m_swapChain)
    {
        if (GFX_FAILED(m_swapChain->GetBuffer(0, IID_PPV_ARGS(&m_backBuffer)), "IDXGISwapChain::GetBuffer"))
            return false;
    }
    else
    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = m_width;
        td.Height = m_height;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = kBackBufferFormat;
        td.SampleDesc = { 1, 0 };
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (GFX_FAILED(m_device->CreateTexture2D(&td, nullptr, &m_backBuffer), "Create offscreen target"))
            return false;
    }
    if (GFX_FAILED(m_device->CreateRenderTargetView(m_backBuffer.Get(), nullptr, &m_backBufferRTV), "CreateRenderTargetView"))
        return false;

    // MSAA: pick the highest supported count <= requested.
    m_msaaSamples = 1;
    if (m_desc.AntiAliasing)
    {
        for (UINT samples = std::clamp(m_desc.MsaaSamples, 1u, 8u); samples > 1; samples /= 2)
        {
            UINT quality = 0;
            if (SUCCEEDED(m_device->CheckMultisampleQualityLevels(kBackBufferFormat, samples, &quality)) && quality > 0)
            {
                m_msaaSamples = samples;
                break;
            }
        }
    }

    D3D11_TEXTURE2D_DESC td{};
    td.Width = m_width;
    td.Height = m_height;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.SampleDesc = { m_msaaSamples, 0 };
    td.Usage = D3D11_USAGE_DEFAULT;

    if (m_msaaSamples > 1)
    {
        td.Format = kBackBufferFormat;
        td.BindFlags = D3D11_BIND_RENDER_TARGET;
        if (GFX_FAILED(m_device->CreateTexture2D(&td, nullptr, &m_msaaTarget), "Create MSAA target") ||
            GFX_FAILED(m_device->CreateRenderTargetView(m_msaaTarget.Get(), nullptr, &m_msaaRTV), "Create MSAA RTV"))
            return false;
    }

    if (m_desc.CreateDepthBuffer)
    {
        td.Format = kDepthFormat;
        td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        if (GFX_FAILED(m_device->CreateTexture2D(&td, nullptr, &m_depthBuffer), "Create depth buffer"))
            return false;
        D3D11_DEPTH_STENCIL_VIEW_DESC dsv{};
        dsv.Format = kDepthFormat;
        dsv.ViewDimension = m_msaaSamples > 1 ? D3D11_DSV_DIMENSION_TEXTURE2DMS : D3D11_DSV_DIMENSION_TEXTURE2D;
        if (GFX_FAILED(m_device->CreateDepthStencilView(m_depthBuffer.Get(), &dsv, &m_depthDSV), "CreateDepthStencilView"))
            return false;
    }

    m_viewport = GetFullViewport();
    return true;
}

void Renderer::ReleaseSizeDependentResources()
{
    if (m_context)
    {
        // Unbind so the swap chain buffers have no outstanding references.
        m_context->OMSetRenderTargets(0, nullptr, nullptr);
        m_context->Flush();
    }
    m_depthDSV.Reset();
    m_depthBuffer.Reset();
    m_msaaRTV.Reset();
    m_msaaTarget.Reset();
    m_backBufferRTV.Reset();
    m_backBuffer.Reset();
    InvalidateStateCache();
}

bool Renderer::CreateStateObjects()
{
    // Blend states. Premultiplied alpha is the default: textures, glyphs and
    // vertex colors (premultiplied in the shader) all compose correctly with it.
    struct BlendSetup { BOOL Enable; D3D11_BLEND Src, Dst, SrcA, DstA; };
    const BlendSetup blends[] = {
        { FALSE, D3D11_BLEND_ONE, D3D11_BLEND_ZERO, D3D11_BLEND_ONE, D3D11_BLEND_ZERO },                       // Opaque
        { TRUE, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA },       // Premultiplied
        { TRUE, D3D11_BLEND_ONE, D3D11_BLEND_ONE, D3D11_BLEND_ZERO, D3D11_BLEND_ONE },                          // Additive
        { TRUE, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA }, // StraightAlpha
    };
    for (int i = 0; i < static_cast<int>(BlendMode::Count); ++i)
    {
        D3D11_BLEND_DESC bd{};
        D3D11_RENDER_TARGET_BLEND_DESC& rt = bd.RenderTarget[0];
        rt.BlendEnable = blends[i].Enable;
        rt.SrcBlend = blends[i].Src;
        rt.DestBlend = blends[i].Dst;
        rt.BlendOp = D3D11_BLEND_OP_ADD;
        rt.SrcBlendAlpha = blends[i].SrcA;
        rt.DestBlendAlpha = blends[i].DstA;
        rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        if (GFX_FAILED(m_device->CreateBlendState(&bd, &m_blendStates[i]), "CreateBlendState"))
            return false;
    }

    struct RasterSetup { D3D11_FILL_MODE Fill; D3D11_CULL_MODE Cull; BOOL Scissor; };
    const RasterSetup rasters[] = {
        { D3D11_FILL_SOLID, D3D11_CULL_NONE, FALSE },     // CullNone
        { D3D11_FILL_SOLID, D3D11_CULL_BACK, FALSE },     // CullBack
        { D3D11_FILL_SOLID, D3D11_CULL_NONE, TRUE },      // CullNoneScissor
        { D3D11_FILL_WIREFRAME, D3D11_CULL_NONE, FALSE }, // Wireframe
    };
    for (int i = 0; i < static_cast<int>(RasterizerMode::Count); ++i)
    {
        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = rasters[i].Fill;
        rd.CullMode = rasters[i].Cull;
        rd.FrontCounterClockwise = FALSE;
        rd.DepthClipEnable = TRUE;
        rd.ScissorEnable = rasters[i].Scissor;
        rd.MultisampleEnable = TRUE; // quadrilateral line AA when MSAA is active
        if (GFX_FAILED(m_device->CreateRasterizerState(&rd, &m_rasterizerStates[i]), "CreateRasterizerState"))
            return false;
    }

    struct SamplerSetup { D3D11_FILTER Filter; D3D11_TEXTURE_ADDRESS_MODE Address; UINT Anisotropy; };
    const SamplerSetup samplers[] = {
        { D3D11_FILTER_MIN_MAG_MIP_POINT, D3D11_TEXTURE_ADDRESS_CLAMP, 1 },  // PointClamp
        { D3D11_FILTER_MIN_MAG_MIP_LINEAR, D3D11_TEXTURE_ADDRESS_CLAMP, 1 }, // LinearClamp
        { D3D11_FILTER_MIN_MAG_MIP_LINEAR, D3D11_TEXTURE_ADDRESS_WRAP, 1 },  // LinearWrap
        { D3D11_FILTER_ANISOTROPIC, D3D11_TEXTURE_ADDRESS_CLAMP, 8 },        // AnisotropicClamp
    };
    for (int i = 0; i < static_cast<int>(SamplerMode::Count); ++i)
    {
        D3D11_SAMPLER_DESC sd{};
        sd.Filter = samplers[i].Filter;
        sd.AddressU = sd.AddressV = sd.AddressW = samplers[i].Address;
        sd.MaxAnisotropy = samplers[i].Anisotropy;
        sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sd.MinLOD = 0.0f;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        if (GFX_FAILED(m_device->CreateSamplerState(&sd, &m_samplerStates[i]), "CreateSamplerState"))
            return false;
    }

    struct DepthSetup { BOOL Enable; D3D11_DEPTH_WRITE_MASK Write; };
    const DepthSetup depths[] = {
        { FALSE, D3D11_DEPTH_WRITE_MASK_ZERO }, // Disabled
        { TRUE, D3D11_DEPTH_WRITE_MASK_ALL },   // ReadWrite
        { TRUE, D3D11_DEPTH_WRITE_MASK_ZERO },  // ReadOnly
    };
    for (int i = 0; i < static_cast<int>(DepthMode::Count); ++i)
    {
        D3D11_DEPTH_STENCIL_DESC dd{};
        dd.DepthEnable = depths[i].Enable;
        dd.DepthWriteMask = depths[i].Write;
        dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
        if (GFX_FAILED(m_device->CreateDepthStencilState(&dd, &m_depthStates[i]), "CreateDepthStencilState"))
            return false;
    }
    return true;
}

void Renderer::ReleaseDevice()
{
    ReleaseSizeDependentResources();
    for (auto& s : m_blendStates) s.Reset();
    for (auto& s : m_rasterizerStates) s.Reset();
    for (auto& s : m_samplerStates) s.Reset();
    for (auto& s : m_depthStates) s.Reset();
    m_swapChain.Reset();
    if (m_context)
    {
        m_context->ClearState();
        m_context->Flush(); // release deferred-destroyed objects (needed before recreating a swap chain)
    }
    m_context.Reset();
    m_factory.Reset();
    m_device.Reset();
    InvalidateStateCache();
}

// ---- Frame ----------------------------------------------------------------

bool Renderer::BeginFrame()
{
    if (m_deviceLost && !RecoverDevice())
        return false;
    if (!m_device || !m_backBufferRTV || m_width == 0 || m_height == 0)
        return false;

    m_stats = {};
    m_frameActive = true;
    ID3D11RenderTargetView* rtv = GetRenderTargetView();
    m_context->OMSetRenderTargets(1, &rtv, m_depthDSV.Get());
    m_cache.Scissor = { -1, -1, -1, -1 };
    m_viewport = {}; // force the viewport to be re-applied
    SetViewport(GetFullViewport());
    return true;
}

void Renderer::Clear(const Color& color)
{
    if (!m_context) return;
    const Color p = color.Premultiplied();
    const float rgba[4] = { p.r, p.g, p.b, p.a };
    m_context->ClearRenderTargetView(GetRenderTargetView(), rgba);
    ClearDepth();
}

void Renderer::Clear() { Clear(m_desc.ClearColor); }

void Renderer::ClearDepth(float depth)
{
    if (m_context && m_depthDSV)
        m_context->ClearDepthStencilView(m_depthDSV.Get(), D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, depth, 0);
}

void Renderer::EndFrame()
{
    if (!m_frameActive || !m_context)
        return;
    m_frameActive = false;
    if (m_msaaSamples > 1 && m_msaaTarget)
        m_context->ResolveSubresource(m_backBuffer.Get(), 0, m_msaaTarget.Get(), 0, kBackBufferFormat);
    Present();
    m_lastStats = m_stats;
}

bool Renderer::Present()
{
    if (!m_swapChain)
        return true; // offscreen

    const UINT syncInterval = m_desc.VSync ? 1u : 0u;
    UINT flags = 0;
    // Tearing is only legal with sync interval 0 and never in exclusive fullscreen.
    if (!m_desc.VSync && m_tearingSupported && m_desc.AllowTearing && !m_exclusiveFullscreen)
        flags |= DXGI_PRESENT_ALLOW_TEARING;

    const HRESULT hr = m_swapChain->Present(syncInterval, flags);

    // Flip model: buffer contents are undefined after Present. Telling the
    // driver avoids needless preservation work (especially for MSAA/depth).
    m_context->DiscardView(m_backBufferRTV.Get());
    if (m_msaaRTV) m_context->DiscardView(m_msaaRTV.Get());
    if (m_depthDSV) m_context->DiscardView(m_depthDSV.Get());

    HandlePresentResult(hr);
    return SUCCEEDED(hr);
}

void Renderer::HandlePresentResult(HRESULT hr)
{
    if (SUCCEEDED(hr))
    {
        if (hr == DXGI_STATUS_OCCLUDED && m_exclusiveFullscreen)
        {
            // Alt-Tab out of exclusive fullscreen: DXGI left fullscreen for us.
            BOOL fullscreen = FALSE;
            if (SUCCEEDED(m_swapChain->GetFullscreenState(&fullscreen, nullptr)) && !fullscreen)
            {
                m_exclusiveFullscreen = false;
                LOG_INFO("Exclusive fullscreen was lost (window deactivated)");
            }
        }
        return;
    }
    if (IsDeviceRemovedCode(hr))
    {
        const HRESULT reason = m_device ? m_device->GetDeviceRemovedReason() : hr;
        LOG_ERROR("GPU device lost during Present: {} (reason {})", HResultToString(hr), HResultToString(reason));
        m_deviceLost = true;
        return;
    }
    GFX_FAILED(hr, "IDXGISwapChain::Present");
}

// ---- Size, presentation, quality ---------------------------------------------

bool Renderer::Resize(std::uint32_t width, std::uint32_t height)
{
    if (!m_device || width == 0 || height == 0)
        return false; // minimized: keep the old buffers
    if (width == m_width && height == m_height && m_backBuffer)
        return true;

    ReleaseSizeDependentResources();
    m_width = width;
    m_height = height;
    if (m_swapChain)
    {
        const HRESULT hr = m_swapChain->ResizeBuffers(m_desc.BufferCount, width, height, kBackBufferFormat, SwapChainFlags());
        if (IsDeviceRemovedCode(hr))
        {
            m_deviceLost = true;
            return false;
        }
        if (GFX_FAILED(hr, "IDXGISwapChain::ResizeBuffers"))
            return false;
    }
    const bool ok = CreateSizeDependentResources();
    LOG_DEBUG("Renderer resized to {}x{}", width, height);
    return ok;
}

bool Renderer::SetSwapChainOptions(std::uint32_t bufferCount, bool allowTearing)
{
    bufferCount = std::clamp(bufferCount, 2u, 4u);
    const UINT oldFlags = SwapChainFlags();
    const std::uint32_t oldCount = m_desc.BufferCount;
    m_desc.BufferCount = bufferCount;
    m_desc.AllowTearing = allowTearing;
    if (!m_swapChain)
        return true;

    if (SwapChainFlags() == oldFlags)
    {
        if (bufferCount == oldCount)
            return true;
        // Buffer count alone can change through ResizeBuffers.
        ReleaseSizeDependentResources();
        if (GFX_FAILED(m_swapChain->ResizeBuffers(bufferCount, m_width, m_height, kBackBufferFormat, SwapChainFlags()),
                       "ResizeBuffers(buffer count)"))
            return false;
        return CreateSizeDependentResources();
    }

    // The tearing flag cannot be changed with ResizeBuffers: recreate the swap chain.
    const bool wasExclusive = m_exclusiveFullscreen;
    if (wasExclusive)
        SetExclusiveFullscreen(false);
    ReleaseSizeDependentResources();
    m_swapChain.Reset();
    m_context->ClearState();
    m_context->Flush(); // the old swap chain must be fully released before creating a new one
    InvalidateStateCache();
    if (!CreateSwapChain() || !CreateSizeDependentResources())
        return false;
    LOG_INFO("Swap chain recreated ({} buffers, tearing {})", bufferCount, (SwapChainFlags() & DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING) ? "on" : "off");
    if (wasExclusive)
        LOG_INFO("Exclusive fullscreen must be re-applied by the caller after swap-chain recreation");
    return true;
}

bool Renderer::SetAntiAliasing(bool enabled, std::uint32_t samples)
{
    if (enabled == m_desc.AntiAliasing && samples == m_desc.MsaaSamples)
        return true;
    m_desc.AntiAliasing = enabled;
    m_desc.MsaaSamples = samples;
    if (!m_device)
        return true;
    // Only the MSAA color/depth targets depend on this; the swap chain stays.
    ReleaseSizeDependentResources();
    const bool ok = CreateSizeDependentResources();
    LOG_INFO("Anti-aliasing {} (MSAA x{})", enabled ? "on" : "off", m_msaaSamples);
    return ok;
}

bool Renderer::SetExclusiveFullscreen(bool enable, HMONITOR monitor, std::uint32_t width, std::uint32_t height,
                                      std::uint32_t refreshHz)
{
    if (!m_swapChain)
        return false;

    if (!enable)
    {
        if (!m_exclusiveFullscreen)
            return true;
        const HRESULT hr = m_swapChain->SetFullscreenState(FALSE, nullptr);
        m_exclusiveFullscreen = false;
        return !GFX_FAILED(hr, "SetFullscreenState(FALSE)");
    }

    // Exclusive fullscreen is only possible on an output of the rendering adapter.
    ComPtr<IDXGIDevice> dxgiDevice;
    ComPtr<IDXGIAdapter> adapter;
    if (FAILED(m_device.As(&dxgiDevice)) || FAILED(dxgiDevice->GetAdapter(&adapter)))
        return false;
    ComPtr<IDXGIOutput> output;
    for (UINT i = 0;; ++i)
    {
        ComPtr<IDXGIOutput> candidate;
        if (adapter->EnumOutputs(i, &candidate) == DXGI_ERROR_NOT_FOUND)
            break;
        DXGI_OUTPUT_DESC desc{};
        if (SUCCEEDED(candidate->GetDesc(&desc)) && (monitor == nullptr || desc.Monitor == monitor))
        {
            output = candidate;
            break;
        }
    }
    if (!output)
    {
        LOG_WARNING("Exclusive fullscreen unavailable: the monitor is not driven by the rendering GPU");
        return false;
    }

    if (width > 0 && height > 0)
    {
        DXGI_MODE_DESC wanted{};
        wanted.Width = width;
        wanted.Height = height;
        wanted.RefreshRate = { refreshHz, refreshHz > 0 ? 1u : 0u };
        wanted.Format = kBackBufferFormat;
        DXGI_MODE_DESC closest{};
        if (SUCCEEDED(output->FindClosestMatchingMode(&wanted, &closest, m_device.Get())))
            m_swapChain->ResizeTarget(&closest);
    }

    const HRESULT hr = m_swapChain->SetFullscreenState(TRUE, output.Get());
    if (FAILED(hr))
    {
        LOG_WARNING("SetFullscreenState(TRUE) failed: {}", HResultToString(hr));
        return false;
    }
    m_exclusiveFullscreen = true;

    // DXGI recommends ResizeBuffers after a fullscreen transition; 0x0 means
    // "use the new window client size".
    ReleaseSizeDependentResources();
    if (GFX_FAILED(m_swapChain->ResizeBuffers(m_desc.BufferCount, 0, 0, kBackBufferFormat, SwapChainFlags()),
                   "ResizeBuffers(fullscreen)"))
        return false;
    DXGI_SWAP_CHAIN_DESC1 sd{};
    m_swapChain->GetDesc1(&sd);
    m_width = sd.Width;
    m_height = sd.Height;
    LOG_INFO("Exclusive fullscreen {}x{}", m_width, m_height);
    return CreateSizeDependentResources();
}

// ---- Viewport ---------------------------------------------------------------

void Renderer::SetViewport(const Viewport& viewport)
{
    if (!m_context || viewport == m_viewport)
        return;
    m_viewport = viewport;
    const D3D11_VIEWPORT vp = ToD3D(viewport);
    m_context->RSSetViewports(1, &vp);
}

Viewport Renderer::GetFullViewport() const noexcept
{
    return { 0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height), 0.0f, 1.0f };
}

ID3D11RenderTargetView* Renderer::GetRenderTargetView() const noexcept
{
    return m_msaaRTV ? m_msaaRTV.Get() : m_backBufferRTV.Get();
}

// ---- Buffers ----------------------------------------------------------------

ComPtr<ID3D11Buffer> Renderer::CreateVertexBuffer(const void* data, std::uint32_t stride, std::uint32_t count,
                                                  bool dynamic) const
{
    ComPtr<ID3D11Buffer> buffer;
    if (!m_device || stride == 0 || count == 0 || (!dynamic && !data))
        return buffer;
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = stride * count;
    bd.Usage = dynamic ? D3D11_USAGE_DYNAMIC : D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = dynamic ? D3D11_CPU_ACCESS_WRITE : 0;
    D3D11_SUBRESOURCE_DATA init{ data, 0, 0 };
    GFX_FAILED(m_device->CreateBuffer(&bd, data ? &init : nullptr, &buffer), "CreateBuffer(vertex)");
    return buffer;
}

ComPtr<ID3D11Buffer> Renderer::CreateIndexBuffer(const std::uint32_t* data, std::uint32_t count, bool dynamic) const
{
    ComPtr<ID3D11Buffer> buffer;
    if (!m_device || count == 0 || (!dynamic && !data))
        return buffer;
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = count * static_cast<UINT>(sizeof(std::uint32_t));
    bd.Usage = dynamic ? D3D11_USAGE_DYNAMIC : D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    bd.CPUAccessFlags = dynamic ? D3D11_CPU_ACCESS_WRITE : 0;
    D3D11_SUBRESOURCE_DATA init{ data, 0, 0 };
    GFX_FAILED(m_device->CreateBuffer(&bd, data ? &init : nullptr, &buffer), "CreateBuffer(index)");
    return buffer;
}

ComPtr<ID3D11Buffer> Renderer::CreateConstantBuffer(std::uint32_t sizeBytes) const
{
    ComPtr<ID3D11Buffer> buffer;
    if (!m_device || sizeBytes == 0)
        return buffer;
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = (sizeBytes + 15u) & ~15u;
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    GFX_FAILED(m_device->CreateBuffer(&bd, nullptr, &buffer), "CreateBuffer(constant)");
    return buffer;
}

bool Renderer::UpdateBuffer(ID3D11Buffer* buffer, const void* data, std::uint32_t sizeBytes) const
{
    if (!m_context || !buffer || !data || sizeBytes == 0)
        return false;
    D3D11_BUFFER_DESC bd{};
    buffer->GetDesc(&bd);
    if (sizeBytes > bd.ByteWidth)
    {
        LOG_ERROR("UpdateBuffer: {} bytes exceed buffer size {}", sizeBytes, bd.ByteWidth);
        return false;
    }
    if (bd.Usage == D3D11_USAGE_DYNAMIC)
    {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (GFX_FAILED(m_context->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped), "Map(WRITE_DISCARD)"))
            return false;
        std::memcpy(mapped.pData, data, sizeBytes);
        m_context->Unmap(buffer, 0);
        return true;
    }
    if (bd.Usage == D3D11_USAGE_DEFAULT)
    {
        m_context->UpdateSubresource(buffer, 0, nullptr, data, 0, 0);
        return true;
    }
    LOG_ERROR("UpdateBuffer: buffer is immutable");
    return false;
}

// ---- Cached pipeline state ---------------------------------------------------

void Renderer::SetBlendMode(BlendMode mode)
{
    const int i = static_cast<int>(mode);
    if (!m_context || m_cache.Blend == i) return;
    m_cache.Blend = i;
    m_context->OMSetBlendState(m_blendStates[i].Get(), nullptr, 0xFFFFFFFFu);
    ++m_stats.StateChanges;
}

void Renderer::SetRasterizerMode(RasterizerMode mode)
{
    const int i = static_cast<int>(mode);
    if (!m_context || m_cache.Rasterizer == i) return;
    m_cache.Rasterizer = i;
    m_context->RSSetState(m_rasterizerStates[i].Get());
    ++m_stats.StateChanges;
}

void Renderer::SetDepthMode(DepthMode mode)
{
    const int i = static_cast<int>(mode);
    if (!m_context || m_cache.Depth == i) return;
    m_cache.Depth = i;
    m_context->OMSetDepthStencilState(m_depthStates[i].Get(), 0);
    ++m_stats.StateChanges;
}

void Renderer::SetSampler(std::uint32_t slot, SamplerMode mode)
{
    const int i = static_cast<int>(mode);
    if (!m_context || (slot < kMaxCachedSlots && m_cache.Samplers[slot] == i)) return;
    if (slot < kMaxCachedSlots) m_cache.Samplers[slot] = i;
    ID3D11SamplerState* s = m_samplerStates[i].Get();
    m_context->PSSetSamplers(slot, 1, &s);
    ++m_stats.StateChanges;
}

void Renderer::SetShader(const ShaderProgram* program)
{
    if (!m_context || m_cache.Shader == program) return;
    m_cache.Shader = program;
    m_context->IASetInputLayout(program ? program->GetInputLayout() : nullptr);
    m_context->VSSetShader(program ? program->GetVertexShader() : nullptr, nullptr, 0);
    m_context->PSSetShader(program ? program->GetPixelShader() : nullptr, nullptr, 0);
    ++m_stats.StateChanges;
}

void Renderer::SetTopology(D3D11_PRIMITIVE_TOPOLOGY topology)
{
    const int t = static_cast<int>(topology);
    if (!m_context || m_cache.Topology == t) return;
    m_cache.Topology = t;
    m_context->IASetPrimitiveTopology(topology);
    ++m_stats.StateChanges;
}

void Renderer::SetVertexBuffer(ID3D11Buffer* buffer, std::uint32_t stride, std::uint32_t offset)
{
    if (!m_context || (m_cache.VertexBuffer == buffer && m_cache.VertexStride == stride && m_cache.VertexOffset == offset))
        return;
    m_cache.VertexBuffer = buffer;
    m_cache.VertexStride = stride;
    m_cache.VertexOffset = offset;
    m_context->IASetVertexBuffers(0, 1, &buffer, &stride, &offset);
    ++m_stats.StateChanges;
}

void Renderer::SetIndexBuffer(ID3D11Buffer* buffer, DXGI_FORMAT format)
{
    if (!m_context || m_cache.IndexBuffer == buffer) return;
    m_cache.IndexBuffer = buffer;
    m_context->IASetIndexBuffer(buffer, format, 0);
    ++m_stats.StateChanges;
}

void Renderer::SetTexture(std::uint32_t slot, ID3D11ShaderResourceView* srv)
{
    if (!m_context || (slot < kMaxCachedSlots && m_cache.Textures[slot] == srv)) return;
    if (slot < kMaxCachedSlots) m_cache.Textures[slot] = srv;
    m_context->PSSetShaderResources(slot, 1, &srv);
    ++m_stats.StateChanges;
}

void Renderer::SetConstantBuffer(std::uint32_t slot, ID3D11Buffer* buffer, bool vertexStage, bool pixelStage)
{
    if (!m_context) return;
    const bool cached = slot < kMaxCachedSlots;
    if (vertexStage && !(cached && m_cache.VSConstants[slot] == buffer))
    {
        if (cached) m_cache.VSConstants[slot] = buffer;
        m_context->VSSetConstantBuffers(slot, 1, &buffer);
        ++m_stats.StateChanges;
    }
    if (pixelStage && !(cached && m_cache.PSConstants[slot] == buffer))
    {
        if (cached) m_cache.PSConstants[slot] = buffer;
        m_context->PSSetConstantBuffers(slot, 1, &buffer);
        ++m_stats.StateChanges;
    }
}

void Renderer::SetScissor(const Rect& rect)
{
    if (!m_context) return;
    // Pixel-inclusive coverage of the (continuous) rectangle, clamped to the target.
    const auto w = static_cast<LONG>(m_width), h = static_cast<LONG>(m_height);
    D3D11_RECT r;
    r.left   = std::clamp(static_cast<LONG>(std::floor(rect.Left())), 0L, w);
    r.top    = std::clamp(static_cast<LONG>(std::floor(rect.Top())), 0L, h);
    r.right  = std::clamp(static_cast<LONG>(std::ceil(rect.Right())), r.left, w);
    r.bottom = std::clamp(static_cast<LONG>(std::ceil(rect.Bottom())), r.top, h);
    const D3D11_RECT& c = m_cache.Scissor;
    if (c.left == r.left && c.top == r.top && c.right == r.right && c.bottom == r.bottom) return;
    m_cache.Scissor = r;
    m_context->RSSetScissorRects(1, &r);
    ++m_stats.StateChanges;
}

void Renderer::InvalidateStateCache() noexcept
{
    m_cache = StateCache{};
    m_viewport = {}; // the next SetViewport() re-applies
    // External users of the immediate context (Direct2D's EndDraw) may have
    // changed the output-merger bindings: restore the frame's targets.
    if (m_frameActive && m_context)
    {
        ID3D11RenderTargetView* rtv = GetRenderTargetView();
        m_context->OMSetRenderTargets(1, &rtv, m_depthDSV.Get());
    }
}

// ---- Draw ---------------------------------------------------------------------

void Renderer::Draw(std::uint32_t vertexCount, std::uint32_t startVertex)
{
    if (!m_context || vertexCount == 0) return;
    m_context->Draw(vertexCount, startVertex);
    ++m_stats.DrawCalls;
    m_stats.Vertices += vertexCount;
}

void Renderer::DrawIndexed(std::uint32_t indexCount, std::uint32_t startIndex, std::int32_t baseVertex)
{
    if (!m_context || indexCount == 0) return;
    m_context->DrawIndexed(indexCount, startIndex, baseVertex);
    ++m_stats.DrawCalls;
    m_stats.Vertices += indexCount;
}

// ---- Device loss ----------------------------------------------------------------

void Renderer::AddDeviceListener(IDeviceListener* listener)
{
    if (listener && std::find(m_listeners.begin(), m_listeners.end(), listener) == m_listeners.end())
        m_listeners.push_back(listener);
}

void Renderer::RemoveDeviceListener(IDeviceListener* listener)
{
    std::erase(m_listeners, listener);
}

bool Renderer::RecoverDevice()
{
    LOG_WARNING("Recovering from GPU device loss");
    for (IDeviceListener* l : m_listeners)
        l->OnDeviceLost();

    if (m_swapChain && m_exclusiveFullscreen)
        m_swapChain->SetFullscreenState(FALSE, nullptr);
    m_exclusiveFullscreen = false;
    ReleaseDevice();

    if (!CreateDevice() || !CreateStateObjects() || !CreateSwapChain() || !CreateSizeDependentResources())
    {
        LOG_CRITICAL("Device recovery failed; will retry next frame");
        ReleaseDevice();
        m_deviceLost = true;
        return false;
    }
    m_deviceLost = false;

    bool ok = true;
    for (IDeviceListener* l : m_listeners)
        ok = l->OnDeviceRestored(*this) && ok;
    InvalidateStateCache();
    if (ok) LOG_INFO("GPU device recovered");
    else    LOG_ERROR("GPU device recovered, but some resources failed to restore");
    return ok;
}

bool Renderer::ReadBackBuffer(std::vector<std::uint32_t>& pixelsBGRA)
{
    if (!m_device || !m_backBuffer)
        return false;
    D3D11_TEXTURE2D_DESC td{};
    m_backBuffer->GetDesc(&td);
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    td.MiscFlags = 0;
    ComPtr<ID3D11Texture2D> staging;
    if (GFX_FAILED(m_device->CreateTexture2D(&td, nullptr, &staging), "Create staging texture"))
        return false;
    m_context->CopyResource(staging.Get(), m_backBuffer.Get());

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (GFX_FAILED(m_context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped), "Map(staging)"))
        return false;
    pixelsBGRA.resize(static_cast<std::size_t>(td.Width) * td.Height);
    for (UINT y = 0; y < td.Height; ++y)
        std::memcpy(pixelsBGRA.data() + static_cast<std::size_t>(y) * td.Width,
                    static_cast<const std::uint8_t*>(mapped.pData) + static_cast<std::size_t>(y) * mapped.RowPitch,
                    td.Width * sizeof(std::uint32_t));
    m_context->Unmap(staging.Get(), 0);
    return true;
}
}
