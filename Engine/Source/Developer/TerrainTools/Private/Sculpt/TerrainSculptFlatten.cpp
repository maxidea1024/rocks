// Flatten의 식(Docs/Design/Terrain 8.9.2절 — UE LandscapeEdModePaintTools.cpp:1060–1372).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainSculptMath.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Terrain/TerrainHeightCodec.h>
#include <TerrainTools/Sculpt/TerrainSculpt.h>

namespace rocks {

using namespace terrain_sculpt_math;

namespace {

// 계단 간격의 범위(cm)다. 값 하나가 0인 간격은 나눌 수 없다.
constexpr float FlattenMinInterval = 1.0f;
constexpr float FlattenMaxTerraceInterval = 32768.0f;
constexpr float FlattenMinSmoothness = 0.0001f;
constexpr float FlattenHalf = 0.5f;
constexpr float FlattenDouble = 2.0f;

float FlattenToWorld(uint16 height, const TerrainFlattenRule& rule) noexcept {
    return TerrainHeightCodec::ToLocalHeight(height) * static_cast<float>(rule.scaleZ) +
           static_cast<float>(rule.originZ);
}

uint16 FlattenFromWorld(float height, const TerrainFlattenRule& rule) noexcept {
    return TerrainHeightCodec::FromLocalHeight((height - static_cast<float>(rule.originZ)) /
                                               static_cast<float>(rule.scaleZ));
}

// 간격마다 S자로 오르는 계단의 높이다. smoothness가 작을수록 칸의 가운데에서 가파르게 오른다.
float FlattenTerraceHeight(float height, float interval, float smoothness) noexcept {
    const float level = height / interval;
    const float base = math::Floor(level);
    const float phase = level - base;
    // 뒤 절반은 앞 절반을 뒤집은 것이다.
    const float isSecondHalf = math::Clamp(math::Ceil(phase - FlattenHalf), 0.0f, 1.0f);
    const float mirrored = SculptLerp(phase, 1.0f - phase, isSecondHalf) * FlattenDouble;
    const float power = 1.0f / math::Max(smoothness, FlattenMinSmoothness);
    const float curve = platform::PlatformMath::Pow(mirrored, power) * FlattenHalf;
    return base * interval + SculptLerp(curve, 1.0f - curve, isSecondHalf) * interval;
}

uint16 FlattenPull(TerrainFlattenMode mode, uint16 current, float difference, float target,
                   float amount) noexcept {
    const bool isBlocked = (mode == TerrainFlattenMode::Raise && difference >= 0.0f) ||
                           (mode == TerrainFlattenMode::Lower && difference <= 0.0f);
    return isBlocked ? current : SculptPull(current, target, amount);
}

} // namespace

TerrainFlattenTarget TerrainFlattenTarget::FromHeight(uint16 height) noexcept {
    TerrainFlattenTarget target;
    target.height = height;
    return target;
}

TerrainFlattenTarget TerrainFlattenTarget::FromVertices(const TerrainHeightGrid& grid,
                                                        const Vec2d& position,
                                                        bool isSloped) noexcept {
    const float positionX = static_cast<float>(position.x);
    const float positionY = static_cast<float>(position.y);
    ROCKS_ASSERT(grid.Width() >= 2 && grid.Height() >= 2);
    // 격자의 마지막 줄 위면 한 칸 앞에서 끝까지 간 것으로 본다.
    const int32 x =
        math::Clamp(math::FloorToInt32(positionX), grid.bounds.min.x, grid.bounds.max.x - 2);
    const int32 y =
        math::Clamp(math::FloorToInt32(positionY), grid.bounds.min.y, grid.bounds.max.y - 2);
    const float height00 = static_cast<float>(grid.At(x, y));
    const float height10 = static_cast<float>(grid.At(x + 1, y));
    const float height01 = static_cast<float>(grid.At(x, y + 1));
    const float height11 = static_cast<float>(grid.At(x + 1, y + 1));
    const float alongX = positionX - static_cast<float>(x);
    const float alongY = positionY - static_cast<float>(y);
    const float height = SculptLerp(SculptLerp(height00, height10, alongX),
                                    SculptLerp(height01, height11, alongX), alongY);
    TerrainFlattenTarget target;
    target.height = static_cast<uint16>(SculptClampHeight(height));
    if (!isSloped) {
        return target;
    }

    const Vec3d up(0.0, 0.0, 1.0);
    const Vec3d corner00(0.0, 0.0, static_cast<double>(height00));
    const Vec3d corner10(1.0, 0.0, static_cast<double>(height10));
    const Vec3d corner01(0.0, 1.0, static_cast<double>(height01));
    const Vec3d corner11(1.0, 1.0, static_cast<double>(height11));
    const Vec3d first = Cross(corner00 - corner10, corner10 - corner11).NormalizedOr(up);
    const Vec3d second = Cross(corner11 - corner01, corner01 - corner00).NormalizedOr(up);
    target.isSloped = true;
    target.normal = (first + second).NormalizedOr(up);
    target.planeDistance =
        -Dot(target.normal, Vec3d(static_cast<double>(positionX), static_cast<double>(positionY),
                                  static_cast<double>(height)));
    return target;
}

void TerrainSculpt::Flatten(const TerrainBrushValues& brush, float strength,
                            const TerrainFlattenRule& rule, const TerrainFlattenTarget& target,
                            TerrainHeightGrid& grid) noexcept {
    ROCKS_ASSERT(brush.IsEmpty() || grid.Covers(brush.bounds, 0));
    const bool usesWorldHeight =
        rule.mode == TerrainFlattenMode::Interval || rule.mode == TerrainFlattenMode::Terrace;
    if (target.isSloped) {
        SculptForEach(brush, grid, [&](int32 x, int32 y, float value, uint16& height) noexcept {
            const float amount = math::Clamp(value * strength, 0.0f, 1.0f);
            const double level =
                -(target.normal.x * static_cast<double>(x) +
                  target.normal.y * static_cast<double>(y) + target.planeDistance) /
                target.normal.z;
            const uint16 plane = static_cast<uint16>(SculptClampHeight(static_cast<float>(level)));
            const float difference = static_cast<float>(static_cast<int32>(height) - plane);
            // 세기를 두 번 곱한다(UE와 같다).
            const uint16 moved =
                static_cast<uint16>(static_cast<float>(height) - difference * amount);
            height = FlattenPull(rule.mode, height, difference, static_cast<float>(moved), amount);
        });
        return;
    }

    // scale이 0이면 World 높이를 되돌릴 수 없다.
    if (usesWorldHeight && !(math::Abs(rule.scaleZ) > 0.0)) {
        return;
    }

    if (rule.mode == TerrainFlattenMode::Terrace) {
        const float interval =
            math::Clamp(rule.interval, FlattenMinInterval, FlattenMaxTerraceInterval);
        SculptForEach(brush, grid, [&](int32, int32, float value, uint16& height) noexcept {
            const float amount = math::Clamp(value * strength, 0.0f, 1.0f);
            const float current = FlattenToWorld(height, rule);
            const float stepped = FlattenTerraceHeight(current, interval, rule.smoothness);
            height = FlattenFromWorld(SculptLerp(current, stepped, amount), rule);
        });
        return;
    }

    if (rule.mode == TerrainFlattenMode::Interval) {
        const float interval = rule.interval > 0.0f ? rule.interval : FlattenMinInterval;
        const float level = FlattenToWorld(target.height, rule);
        const float stepped = math::Floor(level / interval + FlattenHalf) * interval;
        SculptForEach(brush, grid, [&](int32, int32, float value, uint16& height) noexcept {
            const float current = FlattenToWorld(height, rule);
            height = FlattenFromWorld(SculptLerp(current, stepped, value), rule);
        });
        return;
    }

    SculptForEach(brush, grid, [&](int32, int32, float value, uint16& height) noexcept {
        const float amount = math::Clamp(value * strength, 0.0f, 1.0f);
        const float difference = static_cast<float>(static_cast<int32>(height) - target.height);
        height =
            FlattenPull(rule.mode, height, difference, static_cast<float>(target.height), amount);
    });
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
