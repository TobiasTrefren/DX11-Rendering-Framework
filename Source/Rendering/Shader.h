// Shader.h: HLSL compilation, caching and binding.
//
// Shader programs (vertex shader + pixel shader + input layout) are compiled
// once from Assets/Shaders/*.hlsl and cached by name. The compiled bytecode is
// kept in memory, so device recovery recreates the shader objects without
// recompiling. Compilation errors are logged with the compiler's messages
// (file, line, column).

#pragma once

#include "Renderer.h"

#include <d3dcompiler.h>

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Gfx
{
    // One element of a vertex input layout. Semantic names are copied, so
    // descriptors may be built from temporaries.
    struct InputElement
    {
        std::string Semantic;
        std::uint32_t SemanticIndex = 0;
        DXGI_FORMAT Format = DXGI_FORMAT_UNKNOWN;
        std::uint32_t Offset = D3D11_APPEND_ALIGNED_ELEMENT;
        std::uint32_t InputSlot = 0;
    };

    struct ShaderDesc
    {
        std::string Name;                    // cache key
        std::filesystem::path File;          // relative to the shader directory, or absolute
        std::string VertexEntry = "VSMain";
        std::string PixelEntry  = "PSMain";
        std::vector<InputElement> Layout;
        std::vector<std::pair<std::string, std::string>> Defines;
    };

    class ShaderProgram
    {
    public:
        [[nodiscard]] const std::string& GetName() const noexcept { return m_desc.Name; }
        [[nodiscard]] ID3D11VertexShader* GetVertexShader() const noexcept { return m_vs.Get(); }
        [[nodiscard]] ID3D11PixelShader* GetPixelShader() const noexcept { return m_ps.Get(); }
        [[nodiscard]] ID3D11InputLayout* GetInputLayout() const noexcept { return m_layout.Get(); }
        [[nodiscard]] bool IsValid() const noexcept { return m_vs && m_ps; }

    private:
        friend class ShaderManager;
        ShaderDesc m_desc;
        ComPtr<ID3DBlob> m_vsBytecode, m_psBytecode;
        ComPtr<ID3D11VertexShader> m_vs;
        ComPtr<ID3D11PixelShader> m_ps;
        ComPtr<ID3D11InputLayout> m_layout;
    };

    class ShaderManager final : public IDeviceListener
    {
    public:
        ShaderManager(Renderer& renderer, std::filesystem::path shaderDirectory);
        ~ShaderManager() override;
        ShaderManager(const ShaderManager&) = delete;
        ShaderManager& operator=(const ShaderManager&) = delete;

        // Compiles (once) and returns the program; cached by desc.Name. Returns
        // nullptr if compilation fails (the error is logged). The pointer stays
        // valid until the manager is destroyed, including across reloads.
        const ShaderProgram* Load(const ShaderDesc& desc);
        [[nodiscard]] const ShaderProgram* Get(std::string_view name) const;

        // Recompiles from disk (hot reload). On failure the previous version stays active.
        bool Reload(std::string_view name);
        std::size_t ReloadAll();

        void OnDeviceLost() override;
        bool OnDeviceRestored(Renderer& renderer) override;

    private:
        bool Compile(const ShaderDesc& desc, ComPtr<ID3DBlob>& vs, ComPtr<ID3DBlob>& ps) const;
        bool CreateObjects(ShaderProgram& program) const;
        [[nodiscard]] std::filesystem::path Resolve(const std::filesystem::path& file) const;

        Renderer& m_renderer;
        std::filesystem::path m_directory;
        std::unordered_map<std::string, std::unique_ptr<ShaderProgram>> m_programs;
    };

    // Typed constant buffer. T must be 16-byte sized (HLSL cbuffer packing).
    template <typename T>
    class ConstantBuffer
    {
        static_assert(sizeof(T) % 16 == 0, "Constant buffer size must be a multiple of 16 bytes");

    public:
        bool Create(const Renderer& renderer) { m_buffer = renderer.CreateConstantBuffer(sizeof(T)); return m_buffer != nullptr; }
        void Release() noexcept { m_buffer.Reset(); }
        bool Update(const Renderer& renderer, const T& data) const { return renderer.UpdateBuffer(m_buffer.Get(), &data, sizeof(T)); }
        [[nodiscard]] ID3D11Buffer* Get() const noexcept { return m_buffer.Get(); }

    private:
        ComPtr<ID3D11Buffer> m_buffer;
    };
}
