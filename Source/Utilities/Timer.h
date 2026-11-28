// Timer.h: steady_clock-based timing primitives.
//
//   Timer         stopwatch with start/stop/reset and accumulated time
//   FrameTimer    per-frame delta time (clamped) and total time
//   FrameLimiter  sleeps until the next frame deadline without busy-waiting
//                 (it uses a high-resolution waitable timer on Windows 10 1803+)

#pragma once

#include <chrono>
#include <cstdint>

namespace Gfx
{
    using Clock = std::chrono::steady_clock;

    class Timer
    {
    public:
        explicit Timer(bool startImmediately = true) noexcept;

        void Start() noexcept;   // resumes; no-op if running
        void Stop() noexcept;    // pauses, keeping the accumulated time
        void Reset() noexcept;   // clears accumulated time; keeps running state
        void Restart() noexcept; // Reset() + Start()
        [[nodiscard]] bool IsRunning() const noexcept { return m_running; }

        [[nodiscard]] Clock::duration Elapsed() const noexcept;
        [[nodiscard]] double ElapsedSeconds() const noexcept;
        [[nodiscard]] double ElapsedMilliseconds() const noexcept;

    private:
        Clock::time_point m_start{};
        Clock::duration m_accumulated{};
        bool m_running = false;
    };

    class FrameTimer
    {
    public:
        // Deltas larger than this (debugger breaks, window drags) are clamped so
        // animations and physics never take one huge step.
        explicit FrameTimer(float maxDeltaSeconds = 0.25f) noexcept;

        // Call once per frame; returns the clamped delta in seconds.
        float Tick() noexcept;
        void Reset() noexcept;

        [[nodiscard]] float DeltaSeconds() const noexcept { return m_delta; }
        [[nodiscard]] float UnclampedDeltaSeconds() const noexcept { return m_rawDelta; }
        [[nodiscard]] double TotalSeconds() const noexcept { return m_total; }
        [[nodiscard]] std::uint64_t FrameCount() const noexcept { return m_frames; }

    private:
        Clock::time_point m_last;
        float m_maxDelta;
        float m_delta = 0.0f, m_rawDelta = 0.0f;
        double m_total = 0.0;
        std::uint64_t m_frames = 0;
    };

    class FrameLimiter
    {
    public:
        FrameLimiter() noexcept;
        ~FrameLimiter();
        FrameLimiter(const FrameLimiter&) = delete;
        FrameLimiter& operator=(const FrameLimiter&) = delete;

        // 0 disables limiting.
        void SetTargetFPS(int fps) noexcept;
        [[nodiscard]] int GetTargetFPS() const noexcept { return m_fps; }

        // Blocks until the next frame is due. Deadlines are scheduled on a fixed
        // cadence, so oversleeping one frame doesn't shift every later frame.
        // After a long stall the schedule re-synchronises instead of bursting.
        void Wait() noexcept;

    private:
        void SleepUntil(Clock::time_point deadline) noexcept;

        int m_fps = 0;
        Clock::duration m_period{};
        Clock::time_point m_next{};
        void* m_waitableTimer = nullptr; // HANDLE on Windows
    };
}
