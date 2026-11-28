#include "Timer.h"

#include <algorithm>
#include <thread>

#if defined(_WIN32)
#include "../Core/Win32.h"
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
#endif

namespace Gfx
{
// ---- Timer ------------------------------------------------------------------

Timer::Timer(bool startImmediately) noexcept
{
    if (startImmediately)
        Start();
}

void Timer::Start() noexcept
{
    if (m_running) return;
    m_start   = Clock::now();
    m_running = true;
}

void Timer::Stop() noexcept
{
    if (!m_running) return;
    m_accumulated += Clock::now() - m_start;
    m_running = false;
}

void Timer::Reset() noexcept
{
    m_accumulated = {};
    m_start = Clock::now();
}

void Timer::Restart() noexcept
{
    m_accumulated = {};
    m_start   = Clock::now();
    m_running = true;
}

Clock::duration Timer::Elapsed() const noexcept
{
    return m_running ? m_accumulated + (Clock::now() - m_start) : m_accumulated;
}

double Timer::ElapsedSeconds() const noexcept
{
    return std::chrono::duration<double>(Elapsed()).count();
}

double Timer::ElapsedMilliseconds() const noexcept
{
    return std::chrono::duration<double, std::milli>(Elapsed()).count();
}

// ---- FrameTimer ---------------------------------------------------------------

FrameTimer::FrameTimer(float maxDeltaSeconds) noexcept : m_last(Clock::now()), m_maxDelta(maxDeltaSeconds) {}

float FrameTimer::Tick() noexcept
{
    const Clock::time_point now = Clock::now();
    m_rawDelta = std::chrono::duration<float>(now - m_last).count();
    m_last     = now;
    m_delta    = std::clamp(m_rawDelta, 0.0f, m_maxDelta);
    m_total   += m_delta;
    ++m_frames;
    return m_delta;
}

void FrameTimer::Reset() noexcept
{
    m_last   = Clock::now();
    m_delta  = m_rawDelta = 0.0f;
    m_total  = 0.0;
    m_frames = 0;
}

// ---- FrameLimiter -------------------------------------------------------------

FrameLimiter::FrameLimiter() noexcept
{
#if defined(_WIN32)
    // High-resolution timers give ~0.5 ms wake-up accuracy without changing
    // the global timer resolution. On older systems, fall back to a regular timer.
    m_waitableTimer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!m_waitableTimer)
        m_waitableTimer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
#endif
}

FrameLimiter::~FrameLimiter()
{
#if defined(_WIN32)
    if (m_waitableTimer)
        CloseHandle(m_waitableTimer);
#endif
}

void FrameLimiter::SetTargetFPS(int fps) noexcept
{
    m_fps = std::max(fps, 0);
    m_period = m_fps > 0 ? std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1.0 / m_fps))
                         : Clock::duration{};
    m_next = Clock::now() + m_period;
}

void FrameLimiter::Wait() noexcept
{
    if (m_fps <= 0)
        return;

    const Clock::time_point now = Clock::now();
    if (now >= m_next + m_period)
    {
        // More than a whole frame late (stall, window drag): re-sync rather than
        // trying to catch up with a burst of unthrottled frames.
        m_next = now + m_period;
        return;
    }
    if (now < m_next)
        SleepUntil(m_next);
    m_next += m_period;
}

void FrameLimiter::SleepUntil(Clock::time_point deadline) noexcept
{
#if defined(_WIN32)
    if (m_waitableTimer)
    {
        const auto remaining = deadline - Clock::now();
        if (remaining > Clock::duration::zero())
        {
            // Relative due time in 100 ns units (negative = relative).
            LARGE_INTEGER due;
            due.QuadPart = -static_cast<LONGLONG>(std::chrono::duration_cast<std::chrono::nanoseconds>(remaining).count() / 100);
            if (SetWaitableTimerEx(m_waitableTimer, &due, 0, nullptr, nullptr, nullptr, 0))
                WaitForSingleObject(m_waitableTimer, INFINITE);
        }
        // Timer granularity can wake us marginally early; yield the remainder
        // (sub-millisecond) instead of oversleeping a whole scheduler tick.
        while (Clock::now() < deadline)
            std::this_thread::yield();
        return;
    }
#endif
    std::this_thread::sleep_until(deadline);
}
}
