#pragma once

#include <algorithm>
#include <cmath>

namespace XBase::Detail::BounceBackend {

struct Scale {
    float horizontal = 1.0f;
    float vertical = 1.0f;
};

inline double Ease(double value, int easing) {
    value = std::clamp(value, 0.0, 1.0);
    if (easing == 1) return (1.0 - std::cos(3.14159265358979323846 * value)) * 0.5;
    if (easing == 2) return value < 0.5 ? 2.0 * value * value : 1.0 - std::pow(-2.0 * value + 2.0, 2.0) * 0.5;
    if (easing == 3) {
        const auto bounce = [](double t) {
            constexpr double n = 7.5625;
            constexpr double d = 2.75;
            if (t < 1.0 / d) return n * t * t;
            if (t < 2.0 / d) {
                t -= 1.5 / d;
                return n * t * t + 0.75;
            }
            if (t < 2.5 / d) {
                t -= 2.25 / d;
                return n * t * t + 0.9375;
            }
            t -= 2.625 / d;
            return n * t * t + 0.984375;
        };
        return value < 0.5 ? (1.0 - bounce(1.0 - 2.0 * value)) * 0.5 : (1.0 + bounce(2.0 * value - 1.0)) * 0.5;
    }
    return value;
}

inline Scale GetScale(double phase, float amplitude, int easing) {
    if (!std::isfinite(phase)) phase = 0.0;
    phase -= std::floor(phase);
    const double wave = phase < 0.5 ? phase * 2.0 : (1.0 - phase) * 2.0;
    const double centered = 2.0 * Ease(wave, easing) - 1.0;
    const double strength = std::isfinite(amplitude) ? std::clamp(static_cast<double>(amplitude), 0.0, 0.75) : 0.20;
    return {
        static_cast<float>(1.0 + strength * centered),
        static_cast<float>(1.0 - strength * centered),
    };
}

inline double AdvancePhase(double phase, double seconds, float bpm) {
    if (!std::isfinite(phase)) phase = 0.0;
    if (!std::isfinite(seconds) || seconds < 0.0 || !std::isfinite(bpm)) return phase;
    phase = std::fmod(phase + seconds * std::clamp(static_cast<double>(bpm), 20.0, 300.0) / 60.0, 1.0);
    return phase < 0.0 ? phase + 1.0 : phase;
}

template <typename Vector, typename Matrix>
Vector DeformDirection(Vector value, const Matrix& basis, Scale scale) {
    const auto& right = basis.right;
    const auto& forward = basis.up;
    const auto& up = basis.at;
    const double cx = forward.y * up.z - forward.z * up.y;
    const double cy = forward.z * up.x - forward.x * up.z;
    const double cz = forward.x * up.y - forward.y * up.x;
    const double determinant = right.x * cx + right.y * cy + right.z * cz;
    if (!std::isfinite(determinant) || std::abs(determinant) < 1e-8) return value;

    const double x = (value.x * cx + value.y * cy + value.z * cz) / determinant * scale.horizontal;
    const double y = (value.x * (up.y * right.z - up.z * right.y)
        + value.y * (up.z * right.x - up.x * right.z)
        + value.z * (up.x * right.y - up.y * right.x)) / determinant * scale.horizontal;
    const double z = (value.x * (right.y * forward.z - right.z * forward.y)
        + value.y * (right.z * forward.x - right.x * forward.z)
        + value.z * (right.x * forward.y - right.y * forward.x)) / determinant * scale.vertical;

    value.x = static_cast<float>(right.x * x + forward.x * y + up.x * z);
    value.y = static_cast<float>(right.y * x + forward.y * y + up.y * z);
    value.z = static_cast<float>(right.z * x + forward.z * y + up.z * z);
    return value;
}

template <typename Vector, typename Matrix>
Vector DeformPosition(Vector value, const Matrix& basis, Scale scale) {
    value.x -= basis.pos.x;
    value.y -= basis.pos.y;
    value.z -= basis.pos.z;
    value = DeformDirection(value, basis, scale);
    value.x += basis.pos.x;
    value.y += basis.pos.y;
    value.z += basis.pos.z;
    return value;
}

template <typename Matrix>
Matrix DeformedMatrix(Matrix value, const Matrix& basis, Scale scale) {
    value.right = DeformDirection(value.right, basis, scale);
    value.up = DeformDirection(value.up, basis, scale);
    value.at = DeformDirection(value.at, basis, scale);
    value.pos = DeformPosition(value.pos, basis, scale);
    value.flags &= ~(0x00020000u | 0x00000003u);
    return value;
}

} // namespace XBase::Detail::BounceBackend
