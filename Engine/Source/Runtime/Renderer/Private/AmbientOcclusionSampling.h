#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/AmbientOcclusion.h>

// 화면 AO CPU 참조의 공용 표본 함수다(Renderer/AmbientOcclusion.cpp SSAO·GroundTruthOcclusion.cpp
// GTAO가 함께 쓴다 — Docs/Design/Renderer 30.4절). GPU 셰이더의 정수 Load·saturate·lerp와 같은
// 순서로 float 계산한다.
namespace rocks::render::detail {

inline float AoSaturate(float value) noexcept {
    // NaN은 0이다(HLSL saturate와 같다).
    return value > 0.0f ? (value < 1.0f ? value : 1.0f) : 0.0f;
}

inline float LerpHlsl(float a, float b, float t) noexcept {
    return a + t * (b - a);
}

inline float Dot3(const float (&a)[3], const float (&b)[3]) noexcept {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

inline float FetchImage(const AmbientOcclusionImage& image, int32 x, int32 y,
                        uint32 channel) noexcept {
    const usize index =
        (static_cast<usize>(y) * static_cast<usize>(image.size.x) + static_cast<usize>(x)) *
            image.channels +
        channel;
    return image.texels[index];
}

inline int32 ClampTexel(int32 texel, int32 size) noexcept {
    return texel < 0 ? 0 : (texel >= size ? size - 1 : texel);
}

// 한 축 point 표본 texel(clamp)이다. 경계에 가까우면 uncertain을 세운다. 정확히 정수인 좌표(2:1
// 축소의 dyadic 값처럼 반올림 없는 식 — GPU add·mul도 정확 반올림이라 같은 값)와 경계 양쪽이
// clamp로 같은 texel이 되는 좌표는 확실하다.
inline int32 PointCoordinate(float uv, int32 size, bool& uncertain) noexcept {
    const float coordinate = uv * static_cast<float>(size);
    const float floored = platform::PlatformMath::Floor(coordinate);
    const float fraction = coordinate - floored;
    const int32 texel = static_cast<int32>(floored);
    const bool nearLower = fraction != 0.0f && fraction < AmbientOcclusionTieTolerance;
    const bool nearUpper = fraction > 1.0f - AmbientOcclusionTieTolerance;
    if (nearLower || nearUpper) {
        const int32 lower = nearLower ? texel - 1 : texel;
        if (ClampTexel(lower, size) != ClampTexel(lower + 1, size)) {
            uncertain = true;
        }
    }

    return ClampTexel(texel, size);
}

inline IntVec2 PointTexel(Vec2 uv, IntVec2 size, bool& uncertain) noexcept {
    return IntVec2(PointCoordinate(uv.x, size.x, uncertain),
                   PointCoordinate(uv.y, size.y, uncertain));
}

// point·clamp 표본(채널 하나)이다.
inline float SamplePoint(const AmbientOcclusionImage& image, Vec2 uv, uint32 channel,
                         bool& uncertain) noexcept {
    const IntVec2 texel = PointTexel(uv, image.size, uncertain);
    return FetchImage(image, texel.x, texel.y, channel);
}

// HZB point 표본(mip은 가까운 정수 — UE SF_Point)이다.
inline float SampleHzb(Span<const AmbientOcclusionImage> hzb, Vec2 uv, float lod,
                       bool& uncertain) noexcept {
    const float shifted = lod + 0.5f;
    const int32 count = static_cast<int32>(hzb.Size());
    for (int32 boundary = 1; boundary < count; ++boundary) {
        if (math::Abs(shifted - static_cast<float>(boundary)) < AmbientOcclusionTieTolerance) {
            uncertain = true;
        }
    }

    int32 level = static_cast<int32>(platform::PlatformMath::Floor(shifted));
    level = level < 0 ? 0 : (level >= count ? count - 1 : level);
    return SamplePoint(hzb[static_cast<usize>(level)], uv, 0, uncertain);
}

// UE TakeSmallerAbsDelta다.
inline float TakeSmallerAbsDelta(float left, float mid, float right) noexcept {
    const float a = mid - left;
    const float b = right - mid;
    return math::Abs(a) < math::Abs(b) ? a : b;
}

} // namespace rocks::render::detail
