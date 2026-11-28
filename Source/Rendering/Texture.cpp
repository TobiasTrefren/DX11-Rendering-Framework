// Texture.cpp: WIC decoding, premultiplied RGBA8 upload, texture cache and device-loss restore.

#include "Texture.h"

#include "../Core/Logger.h"
#include "../Core/StringUtils.h"

#include <wincodec.h>

#if defined(_MSC_VER)
#pragma comment(lib, "windowscodecs.lib")
#endif

#include <algorithm>
#include <cstring>
#include <system_error>
#include <utility>

namespace Gfx
{
    namespace
    {
        constexpr std::uint32_t kMaxPixelDimension = 16384;
        constexpr std::uint32_t kFallbackSize = 64;
        constexpr std::uint32_t kFallbackCell = 8;

        std::string PathToUtf8(const std::filesystem::path& path)
        {
            return WideToUtf8(path.generic_wstring());
        }

        // Normalized absolute path (for the file) and the cache key derived from it.
        void ResolveFilePath(const std::filesystem::path& absolute, std::filesystem::path& resolved, std::string& key)
        {
            std::error_code ec;
            std::filesystem::path canonical = std::filesystem::weakly_canonical(absolute, ec);
            resolved = ec ? absolute.lexically_normal() : canonical.lexically_normal();
#if defined(_WIN32)
            key = ToLowerAscii(PathToUtf8(resolved)); // NTFS paths are case-insensitive
#else
            key = PathToUtf8(resolved);
#endif
        }

        void PremultiplyInPlace(std::vector<std::uint8_t>& rgba)
        {
            for (std::size_t i = 0; i + 3 < rgba.size(); i += 4)
            {
                const std::uint32_t a = rgba[i + 3];
                if (a == 255)
                    continue;
                rgba[i + 0] = static_cast<std::uint8_t>((rgba[i + 0] * a + 127u) / 255u);
                rgba[i + 1] = static_cast<std::uint8_t>((rgba[i + 1] * a + 127u) / 255u);
                rgba[i + 2] = static_cast<std::uint8_t>((rgba[i + 2] * a + 127u) / 255u);
            }
        }

        std::vector<std::uint8_t> MakeCheckerPixels()
        {
            std::vector<std::uint8_t> pixels(static_cast<std::size_t>(kFallbackSize) * kFallbackSize * 4);
            for (std::uint32_t y = 0; y < kFallbackSize; ++y)
            {
                for (std::uint32_t x = 0; x < kFallbackSize; ++x)
                {
                    const bool magenta = ((x / kFallbackCell) + (y / kFallbackCell)) % 2 == 0;
                    std::uint8_t* p = &pixels[(static_cast<std::size_t>(y) * kFallbackSize + x) * 4];
                    p[0] = magenta ? 255 : 0;
                    p[1] = 0;
                    p[2] = magenta ? 255 : 0;
                    p[3] = 255;
                }
            }
            return pixels;
        }
    }

    TextureManager::TextureManager(Renderer& renderer, std::filesystem::path baseDirectory)
        : m_renderer(renderer), m_baseDirectory(std::move(baseDirectory))
    {
    }

    TextureManager::~TextureManager()
    {
        m_renderer.RemoveDeviceListener(this);
        m_cache.clear();
        m_white.reset();
        m_fallback.reset();
        m_wic.Reset();
    }

    bool TextureManager::Initialize()
    {
        if (!m_renderer.GetDevice())
        {
            LOG_ERROR("TextureManager::Initialize: the renderer has no device");
            return false;
        }

        if (!m_wic)
        {
            const HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&m_wic));
            if (GFX_FAILED(hr, "CoCreateInstance(CLSID_WICImagingFactory)"))
                return false;
            m_renderer.AddDeviceListener(this);
        }

        m_white = CreateInternal("<white>", std::vector<std::uint8_t>{ 255, 255, 255, 255 }, 1, 1,
                                 TextureFilter::Point, true, nullptr);
        if (!m_white)
        {
            LOG_ERROR("TextureManager: failed to create the white texture");
            return false;
        }

        m_fallback = CreateInternal("<fallback>", MakeCheckerPixels(), kFallbackSize, kFallbackSize,
                                    TextureFilter::Point, true, nullptr);
        if (!m_fallback)
        {
            LOG_ERROR("TextureManager: failed to create the fallback texture");
            return false;
        }
        m_fallback->m_isFallback = true;
        return true;
    }

    bool TextureManager::Decode(IWICImagingFactory* factory, const std::filesystem::path* file,
                                std::span<const std::byte> memory, std::vector<std::uint8_t>& premultipliedRGBA,
                                std::uint32_t& width, std::uint32_t& height) const
    {
        if (!factory)
            return false;

        ComPtr<IWICBitmapDecoder> decoder;
        HRESULT hr = S_OK;
        if (file)
        {
            hr = factory->CreateDecoderFromFilename(file->c_str(), nullptr, GENERIC_READ,
                                                    WICDecodeMetadataCacheOnDemand, &decoder);
            if (GFX_FAILED(hr, "IWICImagingFactory::CreateDecoderFromFilename"))
                return false;
        }
        else
        {
            if (memory.empty() || memory.size() > 0xFFFFFFFFull)
            {
                LOG_ERROR("Texture decode: invalid memory buffer ({} bytes)", memory.size());
                return false;
            }
            ComPtr<IWICStream> stream;
            hr = factory->CreateStream(&stream);
            if (GFX_FAILED(hr, "IWICImagingFactory::CreateStream"))
                return false;
            // WIC only reads from the buffer; the non-const pointer is an API artifact.
            hr = stream->InitializeFromMemory(reinterpret_cast<BYTE*>(const_cast<std::byte*>(memory.data())),
                                              static_cast<DWORD>(memory.size()));
            if (GFX_FAILED(hr, "IWICStream::InitializeFromMemory"))
                return false;
            hr = factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder);
            if (GFX_FAILED(hr, "IWICImagingFactory::CreateDecoderFromStream"))
                return false;
        }

        ComPtr<IWICBitmapFrameDecode> frame;
        hr = decoder->GetFrame(0, &frame);
        if (GFX_FAILED(hr, "IWICBitmapDecoder::GetFrame"))
            return false;

        ComPtr<IWICFormatConverter> converter;
        hr = factory->CreateFormatConverter(&converter);
        if (GFX_FAILED(hr, "IWICImagingFactory::CreateFormatConverter"))
            return false;
        hr = converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPRGBA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                   WICBitmapPaletteTypeMedianCut);
        if (GFX_FAILED(hr, "IWICFormatConverter::Initialize"))
            return false;

        UINT w = 0, h = 0;
        hr = converter->GetSize(&w, &h);
        if (GFX_FAILED(hr, "IWICBitmapSource::GetSize"))
            return false;
        if (w == 0 || h == 0)
        {
            LOG_ERROR("Texture decode: image has zero size");
            return false;
        }

        ComPtr<IWICBitmapSource> source = converter;
        constexpr UINT kMaxDim = D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION;
        if (w > kMaxDim || h > kMaxDim)
        {
            const double scale = std::min(static_cast<double>(kMaxDim) / w, static_cast<double>(kMaxDim) / h);
            const UINT newW = std::clamp<UINT>(static_cast<UINT>(w * scale), 1u, kMaxDim);
            const UINT newH = std::clamp<UINT>(static_cast<UINT>(h * scale), 1u, kMaxDim);
            ComPtr<IWICBitmapScaler> scaler;
            hr = factory->CreateBitmapScaler(&scaler);
            if (GFX_FAILED(hr, "IWICImagingFactory::CreateBitmapScaler"))
                return false;
            hr = scaler->Initialize(converter.Get(), newW, newH, WICBitmapInterpolationModeFant);
            if (GFX_FAILED(hr, "IWICBitmapScaler::Initialize"))
                return false;
            LOG_WARNING("Texture decode: {}x{} exceeds the D3D11 limit; scaled to {}x{}", w, h, newW, newH);
            source = scaler;
            w = newW;
            h = newH;
        }

        const std::uint64_t stride = static_cast<std::uint64_t>(w) * 4;
        const std::uint64_t bytes = stride * h;
        if (bytes > 0xFFFFFFFFull)
        {
            LOG_ERROR("Texture decode: image too large ({}x{})", w, h);
            return false;
        }
        premultipliedRGBA.resize(static_cast<std::size_t>(bytes));
        hr = source->CopyPixels(nullptr, static_cast<UINT>(stride), static_cast<UINT>(bytes), premultipliedRGBA.data());
        if (GFX_FAILED(hr, "IWICBitmapSource::CopyPixels"))
        {
            premultipliedRGBA.clear();
            return false;
        }
        width = w;
        height = h;
        return true;
    }

    bool TextureManager::Upload(Texture& texture, const std::uint8_t* premultipliedRGBA) const
    {
        ID3D11Device1* device = m_renderer.GetDevice();
        ID3D11DeviceContext1* context = m_renderer.GetContext();
        if (!device || !context || !premultipliedRGBA || texture.m_width == 0 || texture.m_height == 0)
            return false;

        const UINT rowPitch = texture.m_width * 4;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = texture.m_width;
        desc.Height = texture.m_height;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;

        ComPtr<ID3D11Texture2D> tex;
        ComPtr<ID3D11ShaderResourceView> srv;

        if (texture.m_filter == TextureFilter::Point)
        {
            desc.MipLevels = 1;
            desc.Usage = D3D11_USAGE_IMMUTABLE;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA init{};
            init.pSysMem = premultipliedRGBA;
            init.SysMemPitch = rowPitch;
            HRESULT hr = device->CreateTexture2D(&desc, &init, &tex);
            if (GFX_FAILED(hr, "CreateTexture2D (texture)"))
                return false;
            hr = device->CreateShaderResourceView(tex.Get(), nullptr, &srv);
            if (GFX_FAILED(hr, "CreateShaderResourceView (texture)"))
                return false;
        }
        else
        {
            desc.MipLevels = 0; // full chain
            desc.Usage = D3D11_USAGE_DEFAULT;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
            desc.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
            HRESULT hr = device->CreateTexture2D(&desc, nullptr, &tex);
            if (GFX_FAILED(hr, "CreateTexture2D (mipmapped texture)"))
                return false;
            context->UpdateSubresource(tex.Get(), 0, nullptr, premultipliedRGBA, rowPitch, rowPitch * texture.m_height);

            D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
            srvDesc.Format = desc.Format;
            srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Texture2D.MostDetailedMip = 0;
            srvDesc.Texture2D.MipLevels = static_cast<UINT>(-1);
            hr = device->CreateShaderResourceView(tex.Get(), &srvDesc, &srv);
            if (GFX_FAILED(hr, "CreateShaderResourceView (mipmapped texture)"))
                return false;
            context->GenerateMips(srv.Get());
        }

        texture.m_texture = std::move(tex);
        texture.m_srv = std::move(srv);
        return true;
    }

    TextureHandle TextureManager::MakeFallback(std::string_view key, TextureFilter filter) const
    {
        auto texture = std::make_shared<Texture>();
        texture->m_key = std::string(key);
        texture->m_source = Texture::Source::Pixels;
        texture->m_filter = filter;
        texture->m_isFallback = true;
        if (m_fallback)
        {
            texture->m_width = m_fallback->m_width;
            texture->m_height = m_fallback->m_height;
            texture->m_texture = m_fallback->m_texture;
            texture->m_srv = m_fallback->m_srv;
        }
        return texture;
    }

    TextureHandle TextureManager::CreateInternal(std::string key, std::vector<std::uint8_t> premultipliedRGBA,
                                                 std::uint32_t width, std::uint32_t height, TextureFilter filter,
                                                 bool keepPixels, const std::filesystem::path* file) const
    {
        if (width == 0 || height == 0 ||
            premultipliedRGBA.size() != static_cast<std::size_t>(width) * height * 4)
            return nullptr;

        auto texture = std::make_shared<Texture>();
        texture->m_key = std::move(key);
        texture->m_width = width;
        texture->m_height = height;
        texture->m_filter = filter;
        if (file)
        {
            texture->m_source = Texture::Source::File;
            texture->m_path = *file;
        }
        else
        {
            texture->m_source = Texture::Source::Pixels;
        }

        if (!Upload(*texture, premultipliedRGBA.data()))
            return nullptr;
        if (keepPixels)
            texture->m_pixels = std::move(premultipliedRGBA);
        return texture;
    }

    TextureHandle TextureManager::Load(const std::filesystem::path& path, TextureFilter filter)
    {
        const std::filesystem::path absolute = path.is_absolute() ? path : m_baseDirectory / path;
        std::filesystem::path resolved;
        std::string key;
        ResolveFilePath(absolute, resolved, key);

        if (auto it = m_cache.find(key); it != m_cache.end())
            return it->second;

        TextureHandle texture;
        std::error_code ec;
        if (!m_wic)
        {
            LOG_ERROR("Texture '{}': TextureManager is not initialized", PathToUtf8(resolved));
        }
        else if (!std::filesystem::is_regular_file(resolved, ec))
        {
            LOG_ERROR("Texture file not found: '{}' (using fallback)", PathToUtf8(resolved));
        }
        else
        {
            std::vector<std::uint8_t> pixels;
            std::uint32_t width = 0, height = 0;
            if (Decode(m_wic.Get(), &resolved, {}, pixels, width, height))
                texture = CreateInternal(key, std::move(pixels), width, height, filter, false, &resolved);
            if (!texture)
                LOG_ERROR("Failed to load texture '{}' (using fallback)", PathToUtf8(resolved));
        }

        if (!texture)
            texture = MakeFallback(key, filter);
        m_cache.emplace(std::move(key), texture);
        return texture;
    }

    TextureHandle TextureManager::LoadFromMemory(std::string_view key, std::span<const std::byte> encoded,
                                                 TextureFilter filter)
    {
        std::string keyString(key);
        if (auto it = m_cache.find(keyString); it != m_cache.end())
            return it->second;

        TextureHandle texture;
        std::vector<std::uint8_t> pixels;
        std::uint32_t width = 0, height = 0;
        if (!m_wic)
            LOG_ERROR("Texture '{}': TextureManager is not initialized", keyString);
        else if (Decode(m_wic.Get(), nullptr, encoded, pixels, width, height))
            texture = CreateInternal(keyString, std::move(pixels), width, height, filter, true, nullptr);

        if (!texture)
        {
            LOG_ERROR("Failed to decode texture '{}' from memory (using fallback)", keyString);
            texture = MakeFallback(keyString, filter);
        }
        m_cache.emplace(std::move(keyString), texture);
        return texture;
    }

    TextureHandle TextureManager::CreateFromPixels(std::string_view key, std::span<const std::uint8_t> rgba,
                                                   std::uint32_t width, std::uint32_t height, TextureFilter filter)
    {
        std::string keyString(key);
        if (auto it = m_cache.find(keyString); it != m_cache.end())
            return it->second;

        TextureHandle texture;
        if (width == 0 || height == 0 || width > kMaxPixelDimension || height > kMaxPixelDimension)
        {
            LOG_ERROR("CreateFromPixels '{}': invalid size {}x{} (using fallback)", keyString, width, height);
        }
        else if (rgba.size() != static_cast<std::size_t>(width) * height * 4)
        {
            LOG_ERROR("CreateFromPixels '{}': expected {} bytes for {}x{}, got {} (using fallback)", keyString,
                      static_cast<std::size_t>(width) * height * 4, width, height, rgba.size());
        }
        else
        {
            std::vector<std::uint8_t> pixels(rgba.begin(), rgba.end());
            PremultiplyInPlace(pixels);
            texture = CreateInternal(keyString, std::move(pixels), width, height, filter, true, nullptr);
            if (!texture)
                LOG_ERROR("CreateFromPixels '{}': GPU upload failed (using fallback)", keyString);
        }

        if (!texture)
            texture = MakeFallback(keyString, filter);
        m_cache.emplace(std::move(keyString), texture);
        return texture;
    }

    TextureHandle TextureManager::Get(std::string_view key) const
    {
        const auto it = m_cache.find(std::string(key));
        return it != m_cache.end() ? it->second : nullptr;
    }

    void TextureManager::Unload(std::string_view key)
    {
        m_cache.erase(std::string(key));
    }

    std::size_t TextureManager::CollectUnused()
    {
        return static_cast<std::size_t>(
            std::erase_if(m_cache, [](const auto& entry) { return entry.second.use_count() == 1; }));
    }

    void TextureManager::Clear()
    {
        m_cache.clear();
    }

    void TextureManager::OnDeviceLost()
    {
        auto release = [](Texture& texture) {
            texture.m_srv.Reset();
            texture.m_texture.Reset();
        };
        for (auto& [key, texture] : m_cache)
            release(*texture);
        if (m_white)
            release(*m_white);
        if (m_fallback)
            release(*m_fallback);
    }

    bool TextureManager::OnDeviceRestored(Renderer& renderer)
    {
        (void)renderer; // same object as m_renderer; Upload uses m_renderer's new device
        bool ok = true;
        if (!m_white || !Upload(*m_white, m_white->m_pixels.data()))
        {
            LOG_ERROR("TextureManager: failed to restore the white texture");
            ok = false;
        }
        if (!m_fallback || !Upload(*m_fallback, m_fallback->m_pixels.data()))
        {
            LOG_ERROR("TextureManager: failed to restore the fallback texture");
            ok = false;
        }

        auto shareFallback = [this](Texture& texture) {
            texture.m_isFallback = true;
            if (m_fallback)
            {
                texture.m_width = m_fallback->m_width;
                texture.m_height = m_fallback->m_height;
                texture.m_texture = m_fallback->m_texture;
                texture.m_srv = m_fallback->m_srv;
            }
        };

        std::vector<std::uint8_t> pixels;
        for (auto& [key, texture] : m_cache)
        {
            if (texture->m_isFallback)
            {
                shareFallback(*texture);
                continue;
            }

            bool restored = false;
            if (texture->m_source == Texture::Source::File)
            {
                std::uint32_t width = 0, height = 0;
                if (Decode(m_wic.Get(), &texture->m_path, {}, pixels, width, height))
                {
                    texture->m_width = width;
                    texture->m_height = height;
                    restored = Upload(*texture, pixels.data());
                }
            }
            else if (!texture->m_pixels.empty())
            {
                restored = Upload(*texture, texture->m_pixels.data());
            }

            if (!restored)
            {
                LOG_ERROR("Failed to restore texture '{}' after device loss (using fallback)", key);
                shareFallback(*texture);
            }
        }
        return ok;
    }
}
