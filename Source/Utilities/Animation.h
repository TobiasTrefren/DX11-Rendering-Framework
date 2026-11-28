// Animation.h: frame-rate independent easing, tweens and springs.
//
// Everything advances with an explicit delta time in seconds, so results do
// not depend on the frame rate:
//   * Tween<T>  : duration-based transition with an easing curve.
//   * Spring<T> : damped harmonic oscillator, solved analytically per update.
//                 It is exact for any dt (no integration drift between 60 and 240 FPS).
//   * ExpDecay  : exponential smoothing towards a target, dt-correct.
//
// T can be float, Vector2, Vector3, Vector4 or Color: any type with
// T + T, T - T, T * float and a Lerp(T, T, float) overload.

#pragma once

#include "../Math/Math.h"
#include "../Rendering/Color.h"

#include <cmath>
#include <cstdint>
#include <string_view>

namespace Gfx
{
    namespace Easing
    {
        enum class Type : std::uint8_t
        {
            Linear,
            SmoothStep,
            EaseIn,          // quadratic
            EaseOut,
            EaseInOut,
            EaseInCubic,
            EaseOutCubic,
            EaseInOutCubic,
            EaseOutBack,     // slight overshoot
            EaseOutElastic,
            EaseOutBounce,
        };

        [[nodiscard]] constexpr float Linear(float t) noexcept     { return t; }
        [[nodiscard]] constexpr float Smooth(float t) noexcept     { return t * t * (3.0f - 2.0f * t); }
        [[nodiscard]] constexpr float EaseIn(float t) noexcept     { return t * t; }
        [[nodiscard]] constexpr float EaseOut(float t) noexcept    { return t * (2.0f - t); }
        [[nodiscard]] constexpr float EaseInOut(float t) noexcept  { return t < 0.5f ? 2.0f * t * t : -1.0f + (4.0f - 2.0f * t) * t; }
        [[nodiscard]] constexpr float EaseInCubic(float t) noexcept { return t * t * t; }
        [[nodiscard]] constexpr float EaseOutCubic(float t) noexcept { const float u = t - 1.0f; return u * u * u + 1.0f; }
        [[nodiscard]] constexpr float EaseInOutCubic(float t) noexcept
        {
            return t < 0.5f ? 4.0f * t * t * t : 1.0f + 4.0f * (t - 1.0f) * (t - 1.0f) * (t - 1.0f);
        }

        // Evaluates `type` at t; t is clamped to [0, 1]. Output is 0 at t=0 and 1 at t=1
        // (Back/Elastic overshoot in between).
        [[nodiscard]] float Apply(Type type, float t) noexcept;
        [[nodiscard]] std::string_view Name(Type type) noexcept;
    }

    // Exponential approach: moves `current` towards `target`, losing the
    // fraction exp(-rate * dt) of the remaining distance. Calling it twice with
    // dt/2 gives exactly the same result as once with dt.
    template <typename T>
    [[nodiscard]] T ExpDecay(const T& current, const T& target, float rate, float dt) noexcept
    {
        return Lerp(current, target, 1.0f - std::exp(-rate * dt));
    }

    enum class LoopMode : std::uint8_t { None, Loop, PingPong };

    template <typename T>
    class Tween
    {
    public:
        Tween() = default;
        Tween(const T& from, const T& to, float durationSeconds, Easing::Type easing = Easing::Type::EaseInOut,
              LoopMode loop = LoopMode::None) noexcept
            : m_from(from), m_to(to), m_value(from), m_duration(durationSeconds > 0.0f ? durationSeconds : 0.0f),
              m_easing(easing), m_loop(loop), m_complete(false)
        {
            if (m_duration == 0.0f) { m_value = to; m_elapsed = 0.0f; m_complete = (loop == LoopMode::None); }
        }

        // Advances by dt seconds and returns the current value.
        const T& Update(float dt) noexcept
        {
            if (m_complete || m_duration <= 0.0f)
                return m_value;
            m_elapsed += dt > 0.0f ? dt : 0.0f;

            float t;
            if (m_loop == LoopMode::None)
            {
                t = m_elapsed >= m_duration ? 1.0f : m_elapsed / m_duration;
                m_complete = m_elapsed >= m_duration;
            }
            else
            {
                const float cycles = m_elapsed / m_duration;
                const float whole = std::floor(cycles);
                t = cycles - whole;
                if (m_loop == LoopMode::PingPong && (static_cast<std::int64_t>(whole) & 1))
                    t = 1.0f - t;
            }
            m_value = Lerp(m_from, m_to, Easing::Apply(m_easing, t));
            return m_value;
        }

        // Starts a new transition from the current value. Duration and easing are kept.
        void Retarget(const T& to) noexcept { m_from = m_value; m_to = to; m_elapsed = 0.0f; m_complete = false; }
        void Restart() noexcept { m_value = m_from; m_elapsed = 0.0f; m_complete = false; }
        // Jumps to the end immediately.
        void Finish() noexcept { m_value = m_to; m_elapsed = m_duration; m_complete = true; }

        [[nodiscard]] const T& Value() const noexcept { return m_value; }
        [[nodiscard]] const T& Target() const noexcept { return m_to; }
        [[nodiscard]] bool IsComplete() const noexcept { return m_complete; }
        [[nodiscard]] float Progress() const noexcept { return m_duration > 0.0f ? Saturate(m_elapsed / m_duration) : 1.0f; }
        [[nodiscard]] float Duration() const noexcept { return m_duration; }
        void SetEasing(Easing::Type easing) noexcept { m_easing = easing; }

    private:
        T m_from{}, m_to{}, m_value{};
        float m_duration = 0.0f, m_elapsed = 0.0f;
        Easing::Type m_easing = Easing::Type::Linear;
        LoopMode m_loop = LoopMode::None;
        bool m_complete = true;
    };

    // Damped spring following a target. frequencyHz sets how fast it
    // oscillates; dampingRatio < 1 bounces, == 1 is critically damped (fastest
    // without overshoot), > 1 is sluggish.
    template <typename T>
    class Spring
    {
    public:
        Spring() = default;
        explicit Spring(const T& initial, float frequencyHz = 2.0f, float dampingRatio = 1.0f) noexcept
            : m_value(initial), m_target(initial)
        {
            SetParameters(frequencyHz, dampingRatio);
        }

        void SetParameters(float frequencyHz, float dampingRatio) noexcept
        {
            m_omega = kTwoPi * (frequencyHz > 0.0f ? frequencyHz : 0.01f);
            m_zeta  = dampingRatio >= 0.0f ? dampingRatio : 0.0f;
        }
        void SetTarget(const T& target) noexcept { m_target = target; }
        // Teleports without motion.
        void Snap(const T& value) noexcept { m_value = m_target = value; m_velocity = T{}; }
        void AddImpulse(const T& velocity) noexcept { m_velocity = m_velocity + velocity; }

        const T& Update(float dt) noexcept
        {
            if (!(dt > 0.0f))
                return m_value;

            const T x0 = m_value - m_target; // displacement from rest
            const T v0 = m_velocity;
            const float w = m_omega, z = m_zeta;

            if (std::fabs(z - 1.0f) < 1e-4f) // critically damped
            {
                const float e = std::exp(-w * dt);
                const T c = v0 + x0 * w;
                m_value    = m_target + (x0 + c * dt) * e;
                m_velocity = (v0 - c * (w * dt)) * e;
            }
            else if (z < 1.0f) // under-damped
            {
                const float wd = w * std::sqrt(1.0f - z * z);
                const float e = std::exp(-z * w * dt);
                const float cs = std::cos(wd * dt), sn = std::sin(wd * dt);
                const T b = (v0 + x0 * (z * w)) * (1.0f / wd);
                m_value    = m_target + (x0 * cs + b * sn) * e;
                m_velocity = (v0 * cs - (x0 * wd + b * (z * w)) * sn) * e;
            }
            else // over-damped
            {
                const float s = std::sqrt(z * z - 1.0f);
                const float r1 = -w * (z - s), r2 = -w * (z + s);
                const T c2 = (v0 - x0 * r1) * (1.0f / (r2 - r1));
                const T c1 = x0 - c2;
                const float e1 = std::exp(r1 * dt), e2 = std::exp(r2 * dt);
                m_value    = m_target + c1 * e1 + c2 * e2;
                m_velocity = c1 * (r1 * e1) + c2 * (r2 * e2);
            }
            return m_value;
        }

        [[nodiscard]] const T& Value() const noexcept { return m_value; }
        [[nodiscard]] const T& Velocity() const noexcept { return m_velocity; }
        [[nodiscard]] const T& Target() const noexcept { return m_target; }

        // True when both displacement and velocity are below `epsilon`.
        [[nodiscard]] bool IsSettled(float epsilon = 1e-3f) const noexcept
        {
            return Magnitude(m_value - m_target) < epsilon && Magnitude(m_velocity) < epsilon;
        }

    private:
        static float Magnitude(float v) noexcept { return std::fabs(v); }
        static float Magnitude(const Vector2& v) noexcept { return v.Length(); }
        static float Magnitude(const Vector3& v) noexcept { return v.Length(); }
        static float Magnitude(const Vector4& v) noexcept { return v.Length(); }
        static float Magnitude(const Color& c) noexcept { return std::sqrt(c.r * c.r + c.g * c.g + c.b * c.b + c.a * c.a); }

        T m_value{}, m_target{}, m_velocity{};
        float m_omega = kTwoPi * 2.0f, m_zeta = 1.0f;
    };

    // Named transition types for common UI properties.
    using PositionTransition = Tween<Vector2>;
    using SizeTransition     = Tween<Vector2>;
    using ColorTransition    = Tween<Color>;
    using OpacityTransition  = Tween<float>;
}
