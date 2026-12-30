// 칠 layer weight의 식(Docs/Design/Terrain 8.10.2절 — UE LandscapeEdModePaintTools.cpp:250–460,
// 1560–1680).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <TerrainTools/Paint/TerrainPaint.h>

namespace rocks {

namespace {

constexpr float PaintMaxWeight = static_cast<float>(TerrainPaint::MaxWeight);
// 목표 값을 쓰는 잡음의 진폭이다. 옮기면 0–255가 된다.
constexpr float PaintNoiseHalf = PaintMaxWeight / 2.0f;

// 실수를 0–255로 자른다. 정수로 바꾸다 넘치지 않는다.
float PaintClamp(float value) noexcept {
    return math::Clamp(value, 0.0f, PaintMaxWeight);
}

// UE FMath::Lerp의 식이다.
float PaintLerp(float from, float to, float amount) noexcept {
    return from + amount * (to - from);
}

} // namespace

float TerrainPaint::Strength(float toolStrength, float gamma) noexcept {
    return toolStrength > 0.0f ? platform::PlatformMath::Pow(toolStrength, gamma) : 0.0f;
}

int32 TerrainPaint::Amount(float brush, float strength) noexcept {
    // 어떤 weight든 끝까지 옮기는 양이면 충분하다. 큰 세기가 정수를 넘지 않게 자른다.
    const float amount = PaintClamp(brush * math::Max(strength * PaintMaxWeight, 1.0f));
    return math::RoundToInt32(amount);
}

uint8 TerrainPaint::Raise(uint8 source, uint8 current, int32 amount) noexcept {
    const int32 raised = math::Max(static_cast<int32>(source) + amount, int32{current});
    return static_cast<uint8>(math::Min(raised, MaxWeight));
}

uint8 TerrainPaint::Lower(uint8 source, uint8 current, int32 amount) noexcept {
    const int32 lowered = math::Min(static_cast<int32>(source) - amount, int32{current});
    return static_cast<uint8>(math::Max(lowered, 0));
}

uint8 TerrainPaint::TargetWeight(float targetValue) noexcept {
    return static_cast<uint8>(PaintClamp(targetValue * PaintMaxWeight));
}

uint8 TerrainPaint::Approach(uint8 current, uint8 target, float amount) noexcept {
    const float from = static_cast<float>(current);
    const float to = static_cast<float>(target);
    const float ratio = math::Clamp(amount, 0.0f, 1.0f);
    if (current == target || !(ratio > 0.0f)) {
        return current;
    }

    const float moved = PaintLerp(from, to, ratio);
    if (moved == from) {
        // 아주 약한 붓이다. float에 남지 않는 만큼도 1은 움직인다.
        return static_cast<uint8>(from > to ? current - 1 : current + 1);
    }

    return static_cast<uint8>(from > to ? math::Floor(moved) : math::Ceil(moved));
}

uint8 TerrainPaint::AddNoise(uint8 current, float sample, float amplitude,
                             TerrainNoiseMode mode) noexcept {
    float change = sample * amplitude;
    // 진폭만큼 옮겨 한쪽으로만 움직이게 한다.
    if (mode == TerrainNoiseMode::Add) {
        change += amplitude;
    } else if (mode == TerrainNoiseMode::Subtract) {
        change -= amplitude;
    }

    return static_cast<uint8>(PaintClamp(static_cast<float>(current) + change));
}

uint8 TerrainPaint::ApproachNoise(uint8 current, float sample, float targetValue, float amount,
                                  TerrainNoiseMode mode) noexcept {
    const float from = static_cast<float>(current);
    float target = (sample * PaintNoiseHalf + PaintNoiseHalf) * targetValue;
    if (mode == TerrainNoiseMode::Subtract) {
        target += (1.0f - targetValue) * PaintNoiseHalf;
    }

    const bool isSkipped = (mode == TerrainNoiseMode::Add && from >= target) ||
                           (mode == TerrainNoiseMode::Subtract && from <= target);
    return isSkipped ? current
                     : static_cast<uint8>(
                           math::RoundToInt32(PaintClamp(PaintLerp(from, target, amount))));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
