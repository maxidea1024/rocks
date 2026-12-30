#include "MaterialSceneStoredColor.h"

#include "CpuDisplayColor.h"

#include <Core/Math/MathUtility.h>
#include <math.h>

using namespace rocks;

namespace sandbox {

namespace material_scene_stored_color_cpp {

// LayeredSurfaceTypes.rsh의 LayeredColorRedGreenBits와 LayeredColorBlueBits다.
constexpr Vec3d MaxCodes(127.0, 127.0, 63.0);
// LayeredClosureSurface.rsh의 LayeredAssumedDielectricF0과 LayeredDielectricF0Limit이다.
constexpr double DielectricF0 = 0.04;
constexpr double DielectricF0Limit = 0.08;
constexpr double ByteMax = 255.0;
// 반올림이 갈릴 수 있는 폭(8 bit 칸)이다.
constexpr double SrgbSlack = 0.1;
// 잡음의 경계 바로 위를 고르는 여유다.
constexpr double NoiseStep = 1.0e-9;

double Fraction(double value) noexcept {
    return value - math::Floor(value);
}

double DecodeSrgb(double encoded) noexcept {
    return encoded <= 0.04045 ? encoded / 12.92 : pow((encoded + 0.055) / 1.055, 2.4);
}

Vec3d CodesOf(const Vec3d& color) noexcept {
    return Vec3d(math::Sqrt(color.x), math::Sqrt(color.y), math::Sqrt(color.z)) * MaxCodes;
}

Vec3d ReduceColor(const Vec3d& color, double noise) noexcept {
    const Vec3d codes = CodesOf(color);
    const Vec3d signal(math::Min(math::Floor(codes.x + noise), MaxCodes.x) / MaxCodes.x,
                       math::Min(math::Floor(codes.y + noise), MaxCodes.y) / MaxCodes.y,
                       math::Min(math::Floor(codes.z + noise), MaxCodes.z) / MaxCodes.z);
    return signal * signal;
}

double LargestOf(const Vec3d& value) noexcept {
    return math::Max(value.x, math::Max(value.y, value.z));
}

struct MetallicColor {
    Vec3d baseColor;
    double metallic = 0.0;
};

// 셰이더의 LayeredMetallicFromSlab과 같은 식이다.
MetallicColor MetallicFromSlab(const Vec3d& diffuse, const Vec3d& f0) noexcept {
    const double largestF0 = LargestOf(f0);
    if (largestF0 <= DielectricF0Limit) {
        return MetallicColor{diffuse, 0.0};
    }

    const double b = LargestOf(diffuse) + largestF0 - 2.0 * DielectricF0;
    const double discriminant = b * b - 4.0 * DielectricF0 * (DielectricF0 - largestF0);
    const double metallic = math::Clamp(
        (math::Sqrt(math::Max(discriminant, 0.0)) - b) / (2.0 * DielectricF0), 0.0, 1.0);
    const auto channel = [metallic](double diffuseValue, double f0Value) noexcept {
        const double fromDiffuse = diffuseValue / math::Max(1.0 - metallic, 1.0e-4);
        const double fromF0 = math::Clamp(
            (f0Value - DielectricF0 * (1.0 - metallic)) / math::Max(metallic, 1.0e-4), 0.0, 1.0);
        const double weight = metallic * metallic;
        return math::Clamp(fromDiffuse + (fromF0 - fromDiffuse) * weight, 0.0, 1.0);
    };
    return MetallicColor{
        Vec3d(channel(diffuse.x, f0.x), channel(diffuse.y, f0.y), channel(diffuse.z, f0.z)),
        metallic};
}

} // namespace material_scene_stored_color_cpp

using namespace material_scene_stored_color_cpp;

SurfaceStorage SurfaceStorageOf(bool deferred, bool layered) noexcept {
    if (!deferred) {
        return SurfaceStorage::None;
    }

    return layered ? SurfaceStorage::Layered : SurfaceStorage::GBuffer;
}

StoredDiffuse::StoredDiffuse(const Vec3d& baseColor, double metallic,
                             SurfaceStorage storage) noexcept {
    if (storage == SurfaceStorage::None) {
        for (auto& state : ratios_) {
            for (Vec3d& ratio : state) {
                ratio = Vec3d::Splat(1.0);
            }
        }

        return;
    }

    const Vec3d diffuse = baseColor * (1.0 - metallic);
    const Vec3d f0 = Vec3d::Splat(DielectricF0 * (1.0 - metallic)) + baseColor * metallic;
    const Vec3d diffuseCodes = CodesOf(diffuse);
    const Vec3d f0Codes = CodesOf(f0);
    // 채널마다 잡음이 이 값 이상이면 큰 쪽 부호를 고른다.
    const double thresholds[StateCount] = {0.0,
                                           1.0 - Fraction(diffuseCodes.x),
                                           1.0 - Fraction(diffuseCodes.y),
                                           1.0 - Fraction(diffuseCodes.z),
                                           1.0 - Fraction(f0Codes.x),
                                           1.0 - Fraction(f0Codes.y),
                                           1.0 - Fraction(f0Codes.z)};
    for (uint32 state = 0; state < StateCount; ++state) {
        // 부호가 정수면 경계가 1이 되고, 그때의 조합은 0일 때와 같다.
        const double noise =
            thresholds[state] < 1.0 - NoiseStep ? thresholds[state] + NoiseStep : 0.0;
        // GBuffer는 줄이지 않은 색을 적으므로 조합이 모두 같다.
        const MetallicColor color =
            storage == SurfaceStorage::Layered
                ? MetallicFromSlab(ReduceColor(diffuse, noise), ReduceColor(f0, noise))
                : MetallicColor{baseColor, metallic};
        const double storedMetallic = math::Floor(color.metallic * ByteMax + 0.5) / ByteMax;
        for (uint32 rounding = 0; rounding < RoundingCount; ++rounding) {
            const double bias = 0.5 + (rounding == 0 ? -SrgbSlack : SrgbSlack);
            const auto channel = [&](double stored, double original) noexcept {
                const double code = math::Floor(EncodeSrgb(stored) * ByteMax + bias);
                return DecodeSrgb(code / ByteMax) * (1.0 - storedMetallic) / original;
            };
            ratios_[state][rounding] =
                Vec3d(channel(color.baseColor.x, diffuse.x), channel(color.baseColor.y, diffuse.y),
                      channel(color.baseColor.z, diffuse.z));
        }
    }
}

Vec3d StoredDiffuse::Restore(const Vec3d& lit, const Vec3d& expected) const noexcept {
    const auto nearest = [](double seen, double left, double right) noexcept {
        return math::Abs(seen / left - 1.0) <= math::Abs(seen / right - 1.0) ? left : right;
    };
    const Vec3d seen(lit.x / expected.x, lit.y / expected.y, lit.z / expected.z);
    Vec3d best = lit;
    double bestError = 1.0e9;
    for (const auto& state : ratios_) {
        const Vec3d ratio(nearest(seen.x, state[0].x, state[1].x),
                          nearest(seen.y, state[0].y, state[1].y),
                          nearest(seen.z, state[0].z, state[1].z));
        const double error = math::Max(
            math::Abs(seen.x / ratio.x - 1.0),
            math::Max(math::Abs(seen.y / ratio.y - 1.0), math::Abs(seen.z / ratio.z - 1.0)));
        if (error < bestError) {
            bestError = error;
            best = Vec3d(lit.x / ratio.x, lit.y / ratio.y, lit.z / ratio.z);
        }
    }

    return best;
}

Vec3d StoredDiffuse::Lowest() const noexcept {
    Vec3d lowest = ratios_[0][0];
    for (const auto& state : ratios_) {
        for (const Vec3d& ratio : state) {
            lowest = Vec3d(math::Min(lowest.x, ratio.x), math::Min(lowest.y, ratio.y),
                           math::Min(lowest.z, ratio.z));
        }
    }

    return lowest;
}

} // namespace sandbox
