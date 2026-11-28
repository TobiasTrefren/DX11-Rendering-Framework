#include "Performance.h"

#include "../Rendering/Draw.h"
#include "../Core/Logger.h"

#include <psapi.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <iterator>
#include <string>

namespace Gfx
{
namespace
{
    constexpr float kSmoothingTimeConstant = 0.25f; // seconds
    constexpr float kMemorySampleInterval  = 0.5f;  // seconds
    constexpr float kGraphReference60Ms    = 1000.0f / 60.0f;
    constexpr float kGraphReference30Ms    = 1000.0f / 30.0f;
}

Performance::Performance(Renderer& renderer, int historySize) : m_renderer(renderer)
{
    SetHistorySize(historySize);
}

Performance::~Performance()
{
    m_renderer.RemoveDeviceListener(this);
}

bool Performance::Initialize()
{
    const bool ok = CreateQueries();
    m_renderer.AddDeviceListener(this);
    UpdateMemory();
    return ok;
}

void Performance::SetHistorySize(int samples)
{
    const int clamped = std::clamp(samples, 16, 4096);
    m_history.assign(static_cast<std::size_t>(clamped), 0.0f);
    m_historyHead  = 0;
    m_historyCount = 0;
    m_graphPoints.reserve(m_history.size());
    RecomputeHistoryStats();
}

bool Performance::CreateQueries()
{
    for (QuerySlot& slot : m_queries)
        slot = {};
    m_queryIndex = 0;
    m_frameOpen  = false;

    ID3D11Device1* device = m_renderer.GetDevice();
    if (!device)
        return false;

    D3D11_QUERY_DESC disjointDesc{};
    disjointDesc.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
    D3D11_QUERY_DESC timestampDesc{};
    timestampDesc.Query = D3D11_QUERY_TIMESTAMP;

    for (QuerySlot& slot : m_queries)
    {
        if (GFX_FAILED(device->CreateQuery(&disjointDesc, slot.Disjoint.GetAddressOf()), "CreateQuery(TIMESTAMP_DISJOINT)") ||
            GFX_FAILED(device->CreateQuery(&timestampDesc, slot.Start.GetAddressOf()), "CreateQuery(TIMESTAMP start)") ||
            GFX_FAILED(device->CreateQuery(&timestampDesc, slot.End.GetAddressOf()), "CreateQuery(TIMESTAMP end)"))
        {
            for (QuerySlot& s : m_queries)
                s = {};
            LOG_WARNING("GPU timing unavailable");
            return false;
        }
    }
    return true;
}

void Performance::CollectGpuResults()
{
    ID3D11DeviceContext1* ctx = m_renderer.GetContext();
    if (!ctx)
        return;

    // Oldest pending slot first: the one right after the current index.
    for (std::uint32_t i = 0; i < kQueryLatency; ++i)
    {
        QuerySlot& slot = m_queries[(m_queryIndex + i) % kQueryLatency];
        if (!slot.Pending || !slot.Disjoint)
            continue;

        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT disjoint{};
        if (ctx->GetData(slot.Disjoint.Get(), &disjoint, sizeof(disjoint), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK)
            continue;
        UINT64 start = 0, end = 0;
        if (ctx->GetData(slot.Start.Get(), &start, sizeof(start), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK ||
            ctx->GetData(slot.End.Get(), &end, sizeof(end), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK)
            continue;

        slot.Pending = false;
        if (disjoint.Disjoint || disjoint.Frequency == 0 || end < start)
            continue; // unreliable (e.g. clock change): ignore this frame

        m_snapshot.GpuRenderMs =
            static_cast<float>(static_cast<double>(end - start) / static_cast<double>(disjoint.Frequency) * 1000.0);
        m_snapshot.GpuTimingAvailable = true;
    }
}

void Performance::UpdateMemory()
{
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof(counters);
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                                sizeof(counters)))
    {
        m_snapshot.ProcessMemoryBytes = counters.PrivateUsage;
        m_snapshot.WorkingSetBytes    = counters.WorkingSetSize;
    }
}

void Performance::RecomputeHistoryStats()
{
    if (m_historyCount == 0)
    {
        m_snapshot.AverageFps = m_snapshot.MinFps = m_snapshot.MaxFps = 0.0f;
        return;
    }
    double sum = 0.0;
    float minMs = GetHistorySample(0), maxMs = minMs;
    for (std::size_t i = 0; i < m_historyCount; ++i)
    {
        const float ms = GetHistorySample(i);
        sum += ms;
        minMs = std::min(minMs, ms);
        maxMs = std::max(maxMs, ms);
    }
    m_snapshot.AverageFps = sum > 0.0 ? static_cast<float>(static_cast<double>(m_historyCount) / (sum / 1000.0)) : 0.0f;
    m_snapshot.MinFps     = maxMs > 0.0f ? 1000.0f / maxMs : 0.0f;
    m_snapshot.MaxFps     = minMs > 0.0f ? 1000.0f / minMs : 0.0f;
}

void Performance::BeginFrame(float deltaSeconds, float unclampedDeltaSeconds)
{
    m_cpuTimer.Restart();

    // ---- Frame time -------------------------------------------------------
    const float frameMs = std::max(unclampedDeltaSeconds, 0.0f) * 1000.0f;
    m_snapshot.DeltaSeconds = deltaSeconds;
    m_snapshot.FrameTimeMs  = frameMs;

    if (!m_history.empty())
    {
        m_history[m_historyHead] = frameMs;
        m_historyHead = (m_historyHead + 1) % m_history.size();
        m_historyCount = std::min(m_historyCount + 1, m_history.size());
    }

    // Frame-rate independent exponential moving average.
    if (m_smoothedFrameMs <= 0.0f)
        m_smoothedFrameMs = frameMs;
    else
    {
        const float dt = std::max(unclampedDeltaSeconds, 0.0f);
        const float alpha = 1.0f - std::exp(-dt / kSmoothingTimeConstant);
        m_smoothedFrameMs += (frameMs - m_smoothedFrameMs) * alpha;
    }
    m_snapshot.Fps = m_smoothedFrameMs > 0.0f ? 1000.0f / m_smoothedFrameMs : 0.0f;
    RecomputeHistoryStats();

    // ---- Renderer statistics and memory -------------------------------------
    const FrameStatistics& stats = m_renderer.GetLastFrameStatistics();
    m_snapshot.DrawCalls = stats.DrawCalls;
    m_snapshot.Vertices  = stats.Vertices;

    m_memorySampleTimer += std::max(unclampedDeltaSeconds, 0.0f);
    if (m_memorySampleTimer >= kMemorySampleInterval)
    {
        m_memorySampleTimer = 0.0f;
        UpdateMemory();
    }

    // ---- GPU timing ---------------------------------------------------------
    m_frameOpen = false;
    ID3D11DeviceContext1* ctx = m_renderer.GetContext();
    if (!ctx || m_renderer.IsDeviceLost())
        return;
    CollectGpuResults();

    QuerySlot& slot = m_queries[m_queryIndex];
    if (!slot.Disjoint || slot.Pending)
        return; // still in flight (GPU far behind) or unavailable: skip this frame
    ctx->Begin(slot.Disjoint.Get());
    ctx->End(slot.Start.Get());
    m_frameOpen = true;
}

void Performance::EndFrame()
{
    m_snapshot.CpuRenderMs = static_cast<float>(m_cpuTimer.ElapsedMilliseconds());

    if (!m_frameOpen)
        return;
    m_frameOpen = false;
    ID3D11DeviceContext1* ctx = m_renderer.GetContext();
    QuerySlot& slot = m_queries[m_queryIndex];
    if (!ctx || !slot.Disjoint)
        return;
    ctx->End(slot.End.Get());
    ctx->End(slot.Disjoint.Get());
    slot.Pending = true;
    m_queryIndex = (m_queryIndex + 1) % kQueryLatency;
}

float Performance::GetHistorySample(std::size_t index) const noexcept
{
    if (index >= m_historyCount || m_history.empty())
        return 0.0f;
    // Oldest sample sits at head - count (mod size).
    const std::size_t size = m_history.size();
    const std::size_t oldest = (m_historyHead + size - m_historyCount) % size;
    return m_history[(oldest + index) % size];
}

void Performance::DrawOverlay(Draw& draw, const Vector2& position, const OverlayOptions& options) const
{
    const PerformanceSnapshot& s = m_snapshot;
    const TextStyle style{};

    const float padding   = draw.Dip(8.0f);
    const float lineGap   = draw.Dip(2.0f);
    const float graphH    = draw.Dip(60.0f);
    const float minWidth  = draw.Dip(260.0f);

    m_lineFps.clear();
    m_lineFrame.clear();
    m_lineStats.clear();

    if (options.ShowFps)
        std::format_to(std::back_inserter(m_lineFps), "FPS {:.0f} (avg {:.0f}, min {:.0f}, max {:.0f})", s.Fps,
                       s.AverageFps, s.MinFps, s.MaxFps);
    if (options.ShowFrameTime)
    {
        std::format_to(std::back_inserter(m_lineFrame), "Frame {:.2f} ms | CPU {:.2f} ms | GPU ", s.FrameTimeMs,
                       s.CpuRenderMs);
        if (s.GpuTimingAvailable)
            std::format_to(std::back_inserter(m_lineFrame), "{:.2f} ms", s.GpuRenderMs);
        else
            m_lineFrame += "n/a";
    }
    if (options.ShowStatistics)
        std::format_to(std::back_inserter(m_lineStats), "Draw calls {} | Vertices {} | Memory {:.1f} MB", s.DrawCalls,
                       s.Vertices, static_cast<double>(s.ProcessMemoryBytes) / (1024.0 * 1024.0));

    const std::string* lines[3] = { &m_lineFps, &m_lineFrame, &m_lineStats };

    // ---- Layout -------------------------------------------------------------
    float contentWidth = 0.0f, textHeight = 0.0f;
    float lineHeights[3] = {};
    int lineCount = 0;
    for (int i = 0; i < 3; ++i)
    {
        if (lines[i]->empty())
            continue;
        const TextMetrics m = draw.MeasureText(*lines[i]);
        lineHeights[i] = m.Height;
        contentWidth = std::max(contentWidth, m.Width);
        textHeight += m.Height;
        ++lineCount;
    }
    if (lineCount > 1)
        textHeight += lineGap * static_cast<float>(lineCount - 1);

    const bool showGraph = options.ShowGraph;
    if (lineCount == 0 && !showGraph)
        return;

    const float panelWidth = std::max(minWidth, contentWidth + 2.0f * padding);
    float panelHeight = 2.0f * padding + textHeight;
    if (showGraph)
        panelHeight += graphH + (lineCount > 0 ? padding : 0.0f);

    const Rect panel{ position.x, position.y, panelWidth, panelHeight };
    draw.DrawFilledRoundedRect(panel, draw.Dip(6.0f), Color(0.0f, 0.0f, 0.0f, 0.7f));

    // ---- Text ---------------------------------------------------------------
    float y = position.y + padding;
    for (int i = 0; i < 3; ++i)
    {
        if (lines[i]->empty())
            continue;
        draw.DrawText(*lines[i], { position.x + padding, y }, style);
        y += lineHeights[i] + lineGap;
    }
    if (lineCount > 0)
        y += padding - lineGap;

    if (!showGraph)
        return;

    // ---- Frame-time graph -------------------------------------------------
    const Rect graph{ position.x + padding, y, panelWidth - 2.0f * padding, graphH };

    float maxSample = 0.0f;
    for (std::size_t i = 0; i < m_historyCount; ++i)
        maxSample = std::max(maxSample, GetHistorySample(i));
    const float topMs = std::max(kGraphReference30Ms, maxSample * 1.1f);
    const auto msToY = [&](float ms) { return graph.Bottom() - std::clamp(ms / topMs, 0.0f, 1.0f) * graph.Height; };

    const float thin = std::max(1.0f, draw.Dip(1.0f));
    const float y60 = msToY(kGraphReference60Ms);
    const float y30 = msToY(kGraphReference30Ms);
    draw.DrawLine({ graph.Left(), y60 }, { graph.Right(), y60 }, Color(0.3f, 0.9f, 0.3f, 0.5f), thin);
    draw.DrawLine({ graph.Left(), y30 }, { graph.Right(), y30 }, Color(0.95f, 0.3f, 0.3f, 0.5f), thin);

    if (m_historyCount >= 2)
    {
        m_graphPoints.clear();
        if (m_graphPoints.capacity() < m_historyCount)
            m_graphPoints.reserve(m_history.size());
        const float step = graph.Width / static_cast<float>(m_historyCount - 1);
        for (std::size_t i = 0; i < m_historyCount; ++i)
            m_graphPoints.push_back({ graph.Left() + step * static_cast<float>(i), msToY(GetHistorySample(i)) });
        draw.DrawPolyline(m_graphPoints, Color(1.0f, 0.85f, 0.2f, 1.0f), std::max(1.0f, draw.Dip(1.5f)));
    }

    // 1px border (inset by half a pixel so it is crisp).
    draw.DrawRect(Rect{ graph.X + 0.5f, graph.Y + 0.5f, graph.Width - 1.0f, graph.Height - 1.0f },
                  Color(1.0f, 1.0f, 1.0f, 0.35f), 1.0f);
}

void Performance::OnDeviceLost()
{
    for (QuerySlot& slot : m_queries)
        slot = {};
    m_queryIndex = 0;
    m_frameOpen  = false;
}

bool Performance::OnDeviceRestored(Renderer& /*renderer*/)
{
    return CreateQueries();
}
}
