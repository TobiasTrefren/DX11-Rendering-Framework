#include "Shader.h"

#include "../Core/Logger.h"

#include <string>

#if defined(_MSC_VER)
#pragma comment(lib, "d3dcompiler.lib")
#endif

namespace Gfx
{
ShaderManager::ShaderManager(Renderer& renderer, std::filesystem::path shaderDirectory)
    : m_renderer(renderer), m_directory(std::move(shaderDirectory))
{
    m_renderer.AddDeviceListener(this);
}

ShaderManager::~ShaderManager()
{
    m_renderer.RemoveDeviceListener(this);
}

std::filesystem::path ShaderManager::Resolve(const std::filesystem::path& file) const
{
    return file.is_absolute() ? file : m_directory / file;
}

bool ShaderManager::Compile(const ShaderDesc& desc, ComPtr<ID3DBlob>& vs, ComPtr<ID3DBlob>& ps) const
{
    const std::filesystem::path path = Resolve(desc.File);
    std::error_code ec;
    if (!std::filesystem::exists(path, ec))
    {
        LOG_ERROR("Shader \"{}\": file not found: {}", desc.Name, path.string());
        return false;
    }

    // D3D_SHADER_MACRO needs stable C strings; desc.Defines owns them.
    std::vector<D3D_SHADER_MACRO> macros;
    macros.reserve(desc.Defines.size() + 1);
    for (const auto& [name, value] : desc.Defines)
        macros.push_back({ name.c_str(), value.c_str() });
    macros.push_back({ nullptr, nullptr });

    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_WARNINGS_ARE_ERRORS;
#if defined(_DEBUG)
    flags |= D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
#else
    flags |= D3DCOMPILE_OPTIMIZATION_LEVEL3;
#endif

    auto compileStage = [&](const std::string& entry, const char* target, ComPtr<ID3DBlob>& out) {
        ComPtr<ID3DBlob> errors;
        const HRESULT hr = D3DCompileFromFile(path.c_str(), macros.data(), D3D_COMPILE_STANDARD_FILE_INCLUDE,
                                              entry.c_str(), target, flags, 0, &out, &errors);
        if (FAILED(hr))
        {
            // Compiler messages already contain file(line,col): error X####: text
            const std::string message = errors ? std::string(static_cast<const char*>(errors->GetBufferPointer()),
                                                             errors->GetBufferSize())
                                               : HResultToString(hr);
            LOG_ERROR("Shader \"{}\" {} ({}) failed to compile:\n{}", desc.Name, entry, target, message);
            return false;
        }
        return true;
    };

    return compileStage(desc.VertexEntry, "vs_5_0", vs) && compileStage(desc.PixelEntry, "ps_5_0", ps);
}

bool ShaderManager::CreateObjects(ShaderProgram& program) const
{
    ID3D11Device1* device = m_renderer.GetDevice();
    if (!device || !program.m_vsBytecode || !program.m_psBytecode)
        return false;

    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11InputLayout> layout;
    if (GFX_FAILED(device->CreateVertexShader(program.m_vsBytecode->GetBufferPointer(), program.m_vsBytecode->GetBufferSize(),
                                              nullptr, &vs), "CreateVertexShader") ||
        GFX_FAILED(device->CreatePixelShader(program.m_psBytecode->GetBufferPointer(), program.m_psBytecode->GetBufferSize(),
                                             nullptr, &ps), "CreatePixelShader"))
        return false;

    if (!program.m_desc.Layout.empty())
    {
        std::vector<D3D11_INPUT_ELEMENT_DESC> elements;
        elements.reserve(program.m_desc.Layout.size());
        for (const InputElement& e : program.m_desc.Layout)
            elements.push_back({ e.Semantic.c_str(), e.SemanticIndex, e.Format, e.InputSlot, e.Offset,
                                 D3D11_INPUT_PER_VERTEX_DATA, 0 });
        if (GFX_FAILED(device->CreateInputLayout(elements.data(), static_cast<UINT>(elements.size()),
                                                 program.m_vsBytecode->GetBufferPointer(),
                                                 program.m_vsBytecode->GetBufferSize(), &layout),
                       "CreateInputLayout"))
            return false;
    }

    program.m_vs = std::move(vs);
    program.m_ps = std::move(ps);
    program.m_layout = std::move(layout);
    return true;
}

const ShaderProgram* ShaderManager::Load(const ShaderDesc& desc)
{
    if (const auto it = m_programs.find(desc.Name); it != m_programs.end())
        return it->second->IsValid() ? it->second.get() : nullptr;

    auto program = std::make_unique<ShaderProgram>();
    program->m_desc = desc;
    if (!Compile(desc, program->m_vsBytecode, program->m_psBytecode) || !CreateObjects(*program))
        return nullptr;

    LOG_INFO("Shader \"{}\" compiled from {}", desc.Name, Resolve(desc.File).filename().string());
    const ShaderProgram* result = program.get();
    m_programs.emplace(desc.Name, std::move(program));
    return result;
}

const ShaderProgram* ShaderManager::Get(std::string_view name) const
{
    for (const auto& [key, program] : m_programs)
        if (key == name)
            return program.get();
    return nullptr;
}

bool ShaderManager::Reload(std::string_view name)
{
    for (auto& [key, program] : m_programs)
    {
        if (key != name)
            continue;
        // Compile into a temporary so a broken edit keeps the working version.
        ShaderProgram candidate;
        candidate.m_desc = program->m_desc;
        if (!Compile(candidate.m_desc, candidate.m_vsBytecode, candidate.m_psBytecode) || !CreateObjects(candidate))
        {
            LOG_WARNING("Shader \"{}\" reload failed; keeping the previous version", key);
            return false;
        }
        program->m_vsBytecode = std::move(candidate.m_vsBytecode);
        program->m_psBytecode = std::move(candidate.m_psBytecode);
        program->m_vs = std::move(candidate.m_vs);
        program->m_ps = std::move(candidate.m_ps);
        program->m_layout = std::move(candidate.m_layout);
        // The program pointer is unchanged, so the renderer's cache would skip
        // rebinding: force it.
        m_renderer.InvalidateStateCache();
        LOG_INFO("Shader \"{}\" reloaded", key);
        return true;
    }
    return false;
}

std::size_t ShaderManager::ReloadAll()
{
    std::size_t reloaded = 0;
    std::vector<std::string> names;
    names.reserve(m_programs.size());
    for (const auto& entry : m_programs)
        names.push_back(entry.first);
    for (const std::string& n : names)
        reloaded += Reload(n) ? 1u : 0u;
    return reloaded;
}

void ShaderManager::OnDeviceLost()
{
    for (auto& entry : m_programs)
    {
        entry.second->m_vs.Reset();
        entry.second->m_ps.Reset();
        entry.second->m_layout.Reset();
    }
}

bool ShaderManager::OnDeviceRestored(Renderer& /*renderer*/)
{
    // Bytecode is device-independent: recreate objects without recompiling.
    bool ok = true;
    for (auto& entry : m_programs)
        ok = CreateObjects(*entry.second) && ok;
    return ok;
}
}
