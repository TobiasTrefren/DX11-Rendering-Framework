// Performance.h: frame timing, GPU timestamp queries, memory and draw statistics.
//
// GPU time is measured with D3D11 timestamp queries in a ring of
// kQueryLatency frames. Results are read with D3D11_ASYNC_GETDATA_DONOTFLUSH
// several frames later, so measuring never stalls the pipeline. If a query is
// still pending when its slot comes round again, that frame is skipped.

#pragma once

#include "../Rendering/Renderer.h"
#include "Timer.h"

#include <array>
#include <cstdint>
#include <vector>

namespace Gfx
{
    class Draw;

    struct PerformanceSnapshot
    {
        float Fps          = 0.0f;   // 1 / smoothed frame time
        float AverageFps   = 0.0f;   // over the history window
        float MinFps       = 0.0f;
        float MaxFps       = 0.0f;
        float FrameTimeMs  = 0.0f;   // last frame (unclamped)
        float DeltaSeconds = 0.0f;   // last frame (as used by the simulation)
        float CpuRenderMs  = 0.0f;   // BeginFrame..EndFrame CPU time
        float GpuRenderMs  = 0.0f;   // GPU time of the most recent resolved frame
        bool GpuTimingAvailable = false;
        std::uint64_t ProcessMemoryBytes = 0; // private bytes (commit charge)
        std::uint64_t WorkingSetBytes    = 0;
        std::uint32_t DrawCalls = 0;
        std::uint64_t Vertices  = 0;
    };

    struct OverlayOptions
    {
        bool ShowFps = true;
        bool ShowFrameTime = true;
        bool ShowStatistics = true;
        bool ShowGraph = true;
    };

    class Performance final : public IDeviceListener
    {
    public:
        static constexpr std::uint32_t kQueryLatency = 5;

        Performance(Renderer& renderer, int historySize);
        ~Performance() override;
        Performance(const Performance&) = delete;
        Performance& operator=(const Performance&) = delete;

        bool Initialize();
        void SetHistorySize(int samples);

        // Call after Renderer::BeginFrame with the frame's delta time. Opens the GPU query.
        void BeginFrame(float deltaSeconds, float unclampedDeltaSeconds);
        // Call after the frame's last draw, before Renderer::EndFrame/Present.
        // Closes the GPU query and collects finished ones without blocking.
        void EndFrame();

        [[nodiscard]] const PerformanceSnapshot& GetSnapshot() const noexcept { return m_snapshot; }
        // Frame times in ms, oldest first.
        [[nodiscard]] std::size_t GetHistoryCount() const noexcept { return m_historyCount; }
        [[nodiscard]] float GetHistorySample(std::size_t index) const noexcept;

        // Draws a compact diagnostics panel (text + frame-time graph) at `position`.
        void DrawOverlay(Draw& draw, const Vector2& position, const OverlayOptions& options) const;

        void OnDeviceLost() override;
        bool OnDeviceRestored(Renderer& renderer) override;

    private:
        struct QuerySlot
        {
            ComPtr<ID3D11Query> Disjoint, Start, End;
            bool Pending = false;
        };

        bool CreateQueries();
        void CollectGpuResults();
        void UpdateMemory();
        void RecomputeHistoryStats();

        Renderer& m_renderer;
        std::array<QuerySlot, kQueryLatency> m_queries;
        std::uint32_t m_queryIndex = 0;
        bool m_frameOpen = false;

        std::vector<float> m_history; // ring buffer of frame times (ms)
        std::size_t m_historyHead = 0, m_historyCount = 0;
        float m_smoothedFrameMs = 0.0f;
        float m_memorySampleTimer = 0.0f; // seconds since the last memory query
        Timer m_cpuTimer{ false };
        PerformanceSnapshot m_snapshot;

        // DrawOverlay scratch (reused every frame to avoid reallocations).
        mutable std::vector<Vector2> m_graphPoints;
        mutable std::string m_lineFps, m_lineFrame, m_lineStats;
    };
}
