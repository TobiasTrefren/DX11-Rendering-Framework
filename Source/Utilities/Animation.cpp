#include "Animation.h"

namespace Gfx::Easing
{
namespace
{
    float BounceOut(float t) noexcept
    {
        constexpr float n = 7.5625f, d = 2.75f;
        if (t < 1.0f / d) return n * t * t;
        if (t < 2.0f / d) { t -= 1.5f / d;  return n * t * t + 0.75f; }
        if (t < 2.5f / d) { t -= 2.25f / d; return n * t * t + 0.9375f; }
        t -= 2.625f / d;
        return n * t * t + 0.984375f;
    }
}

float Apply(Type type, float t) noexcept
{
    t = Saturate(t);
    switch (type)
    {
    case Type::Linear:         return Linear(t);
    case Type::SmoothStep:     return Smooth(t);
    case Type::EaseIn:         return EaseIn(t);
    case Type::EaseOut:        return EaseOut(t);
    case Type::EaseInOut:      return EaseInOut(t);
    case Type::EaseInCubic:    return EaseInCubic(t);
    case Type::EaseOutCubic:   return EaseOutCubic(t);
    case Type::EaseInOutCubic: return EaseInOutCubic(t);
    case Type::EaseOutBack:
    {
        constexpr float c1 = 1.70158f, c3 = c1 + 1.0f;
        const float u = t - 1.0f;
        return 1.0f + c3 * u * u * u + c1 * u * u;
    }
    case Type::EaseOutElastic:
        if (t <= 0.0f || t >= 1.0f) return t;
        return std::pow(2.0f, -10.0f * t) * std::sin((t * 10.0f - 0.75f) * (kTwoPi / 3.0f)) + 1.0f;
    case Type::EaseOutBounce:  return BounceOut(t);
    }
    return t;
}

std::string_view Name(Type type) noexcept
{
    switch (type)
    {
    case Type::Linear:         return "Linear";
    case Type::SmoothStep:     return "SmoothStep";
    case Type::EaseIn:         return "EaseIn";
    case Type::EaseOut:        return "EaseOut";
    case Type::EaseInOut:      return "EaseInOut";
    case Type::EaseInCubic:    return "EaseInCubic";
    case Type::EaseOutCubic:   return "EaseOutCubic";
    case Type::EaseInOutCubic: return "EaseInOutCubic";
    case Type::EaseOutBack:    return "EaseOutBack";
    case Type::EaseOutElastic: return "EaseOutElastic";
    case Type::EaseOutBounce:  return "EaseOutBounce";
    }
    return "?";
}
}
