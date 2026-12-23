#include <IgnisCore/Lightmap/RemoveLightmapFireflies.h>

#include <Core/Algorithms.h>
#include <Core/Containers/InlineArray.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

namespace rocks::ignis {

namespace RemoveLightmapFireflies_cpp {

// 창의 반지름과 texel 수다(UE WindowSize = 2).
constexpr uint32 WindowRadius = 2;
constexpr uint32 WindowTexels = (2 * WindowRadius + 1) * (2 * WindowRadius + 1);

// 이웃보다 밝다고 보는 배율과, 그런 이웃이 이만큼을 넘으면 튀는 texel로 본다(UE 1.01·0.75).
constexpr double BrighterFactor = 1.01;
constexpr double BrighterFraction = 0.75;

struct Neighbor {
    usize texel;
    float brightness;
};

using Brightness = float (*)(const LightmapTexelValue&) noexcept;

template <uint32 Coefficient>
float Luminance(const LightmapTexelValue& texel) noexcept {
    const Vec3& color = texel.coefficients[Coefficient];
    return LightmapLuminanceRed * color.x + LightmapLuminanceGreen * color.y +
           LightmapLuminanceBlue * color.z;
}

float SkyLength(const LightmapTexelValue& texel) noexcept {
    return platform::PlatformMath::Sqrt(texel.skyOcclusion.LengthSquared());
}

class FireflyWindow {
public:
    FireflyWindow(Span<const LightmapTexelValue> source, uint32 width, uint32 height) noexcept
        : source_(source), width_(width), height_(height) {
    }

    // (x, y)에 쓸 값을 가진 texel의 번호다. 튀지 않으면 자기 자신이다.
    usize Find(uint32 x, uint32 y, Brightness brightness) const noexcept {
        const usize own = static_cast<usize>(y) * width_ + x;
        const auto ownBrightness = static_cast<double>(brightness(source_[own]));
        InlineArray<Neighbor, WindowTexels> window;
        uint32 brighter = 0;
        const uint32 lastX = math::Min(x + WindowRadius, width_ - 1);
        const uint32 lastY = math::Min(y + WindowRadius, height_ - 1);
        for (uint32 row = y - math::Min(y, WindowRadius); row <= lastY; ++row) {
            for (uint32 column = x - math::Min(x, WindowRadius); column <= lastX; ++column) {
                const usize texel = static_cast<usize>(row) * width_ + column;
                if (!source_[texel].mapped) {
                    continue;
                }

                const float value = brightness(source_[texel]);
                window.PushBack(Neighbor{texel, value});
                brighter += ownBrightness >= BrighterFactor * static_cast<double>(value) ? 1u : 0u;
            }
        }

        // 전부 0이면 1.01배 조건이 모두 참이지만 바꿀 값도 0이라 결과가 같다.
        if (brighter == 0 || static_cast<double>(brighter) <=
                                 static_cast<double>(window.Size()) * BrighterFraction) {
            return own;
        }

        // 밝은 순서다. 같으면 창 안의 번호 순서라 결과가 하나로 정해진다.
        algo::Sort(Span<Neighbor>(window.Data(), window.Size()),
                   [](const Neighbor& left, const Neighbor& right) noexcept {
                       return left.brightness != right.brightness
                                  ? left.brightness > right.brightness
                                  : left.texel < right.texel;
                   });
        return window[window.Size() / 2].texel;
    }

private:
    Span<const LightmapTexelValue> source_;
    uint32 width_;
    uint32 height_;
};

void CopyPair(const LightmapTexelValue& from, uint32 fromIndex, LightmapTexelValue& to,
              uint32 toIndex) noexcept {
    to.coefficients[toIndex] = from.coefficients[fromIndex];
    to.coefficients[toIndex + 1] = from.coefficients[fromIndex + 1];
}

} // namespace RemoveLightmapFireflies_cpp

Result<void> RemoveLightmapFireflies(Span<const LightmapTexelValue> source, uint32 width,
                                     uint32 height, BakeRowRange rows, const LightmapLayers& layers,
                                     Span<LightmapTexelValue> out) noexcept {
    using namespace RemoveLightmapFireflies_cpp;
    const usize texels = static_cast<usize>(width) * height;
    if (source.Size() != texels || out.Size() != texels || rows.begin > rows.end ||
        rows.end > height) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const FireflyWindow window(source, width, height);
    for (uint32 y = rows.begin; y < rows.end; ++y) {
        for (uint32 x = 0; x < width; ++x) {
            const usize own = static_cast<usize>(y) * width + x;
            LightmapTexelValue& texel = out[own];
            texel = source[own];
            if (!texel.mapped) {
                continue;
            }

            constexpr uint32 Hq = LightmapHqCoefficientIndex;
            constexpr uint32 Lq = LightmapLqCoefficientIndex;
            CopyPair(source[window.Find(x, y, &Luminance<Hq>)], Hq, texel, Hq);
            if (layers.lowQuality == LightmapLowQuality::Separate) {
                CopyPair(source[window.Find(x, y, &Luminance<Lq>)], Lq, texel, Lq);
            } else if (layers.lowQuality == LightmapLowQuality::SameAsHigh) {
                CopyPair(texel, Hq, texel, Lq);
            }

            if (layers.skyOcclusion) {
                texel.skyOcclusion = source[window.Find(x, y, &SkyLength)].skyOcclusion;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ignis
