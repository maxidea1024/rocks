// Flatten 식의 시험이다(Docs/Design/Terrain 8.9.2절 — 에디터 데이터 빌드): 기준 높이와 기울기 읽기,
// 다섯 모드. UE LandscapeEdModePaintTools.cpp의 식을 곧이곧대로 계산한 참조와 비교한다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Platform/PlatformMath.h>
#include <TerrainTools/Sculpt/TerrainFlattenMode.h>
#include <TerrainTools/Sculpt/TerrainFlattenRule.h>
#include <TerrainTools/Sculpt/TerrainFlattenTarget.h>
#include <TerrainTools/Sculpt/TerrainSculpt.h>
#include <TestSupport/Test.h>

#include "TerrainSculptTestSupport.h"

namespace rocks::test::terrain_sculpt::flatten_tests_file {

namespace {

constexpr uint32 LevelSeed = 11;
constexpr uint32 LevelWholeRange = 65536;
constexpr uint16 LevelTarget = 30000;
constexpr float LevelMaxHeight = 65535.0f;
constexpr float LevelMiddle = 32768.0f;
constexpr float LevelUnits = 128.0f;

float LevelLerp(float from, float to, float amount) noexcept {
    return from + amount * (to - from);
}

int32 LevelPull(int32 height, float target, float amount) noexcept {
    const float moved = LevelLerp(static_cast<float>(height), target, amount);
    return static_cast<int32>(static_cast<float>(height) > target ? math::Floor(moved)
                                                                  : math::Ceil(moved));
}

float LevelToWorld(int32 height, const TerrainFlattenRule& rule) noexcept {
    return (static_cast<float>(height) - LevelMiddle) / LevelUnits *
               static_cast<float>(rule.scaleZ) +
           static_cast<float>(rule.originZ);
}

int32 LevelFromWorld(float world, const TerrainFlattenRule& rule) noexcept {
    const float local =
        (world - static_cast<float>(rule.originZ)) / static_cast<float>(rule.scaleZ);
    return static_cast<int32>(
        math::Floor(math::Clamp(local * LevelUnits + LevelMiddle, 0.0f, LevelMaxHeight) + 0.5f));
}

} // namespace

TEST(Terrain_FlattenTargetReads) {
    TerrainHeightGrid grid;
    REQUIRE(grid.Reset(IntRect(IntVec2(4, 6), IntVec2(6, 8))));
    grid.At(4, 6) = 100;
    grid.At(5, 6) = 200;
    grid.At(4, 7) = 300;
    grid.At(5, 7) = 600;
    // x 0.25, y 0.5: 위 125, 아래 375의 가운데다.
    TerrainFlattenTarget target = TerrainFlattenTarget::FromVertices(grid, Vec2d(4.25, 6.5), false);
    CHECK(target.height == 250);
    CHECK(!target.isSloped);
    // 마지막 정점 위의 자리도 이 칸에서 읽는다.
    target = TerrainFlattenTarget::FromVertices(grid, Vec2d(5.0, 7.0), false);
    CHECK(target.height == 600);
    CHECK(TerrainFlattenTarget::FromHeight(1234).height == 1234);

    // 평면 100x + 200y 위의 네 정점이다.
    grid.At(5, 7) = 400;
    target = TerrainFlattenTarget::FromVertices(grid, Vec2d(4.5, 6.5), true);
    REQUIRE(target.isSloped);
    CHECK(target.normal.z > 0.0);
    CHECK(math::Abs(target.normal.x / target.normal.z + 100.0) < 1.0e-6);
    CHECK(math::Abs(target.normal.y / target.normal.z + 200.0) < 1.0e-6);
}

TEST(Terrain_FlattenPullModes) {
    const TerrainBrushValues brush = SculptRoundBrush();
    const TerrainHeightGrid before = SculptRandomGrid(LevelSeed, 0, LevelWholeRange);
    const TerrainFlattenTarget target = TerrainFlattenTarget::FromHeight(LevelTarget);
    const TerrainFlattenMode modes[] = {TerrainFlattenMode::Both, TerrainFlattenMode::Raise,
                                        TerrainFlattenMode::Lower};
    for (const TerrainFlattenMode mode : modes) {
        TerrainFlattenRule rule;
        rule.mode = mode;
        TerrainHeightGrid flat = SculptCopy(before);
        TerrainSculpt::Flatten(brush, 0.4f, rule, target, flat);
        CHECK(!SculptSameGrid(flat, before));
        CHECK(SculptMatches(
            brush, before, flat, 0, [&](int32, int32, float value, int32 height) noexcept {
                const bool isKept = (mode == TerrainFlattenMode::Raise && height >= LevelTarget) ||
                                    (mode == TerrainFlattenMode::Lower && height <= LevelTarget);
                return isKept ? height
                              : LevelPull(height, static_cast<float>(LevelTarget),
                                          math::Clamp(value * 0.4f, 0.0f, 1.0f));
            }));
    }
}

// 기울기 평면은 격자 끝에서 0–65535를 벗어난다. 평면의 높이를 잘라 쓴다.
TEST(Terrain_FlattenSlope) {
    const TerrainBrushValues brush = SculptRoundBrush();
    const TerrainHeightGrid before = SculptRandomGrid(LevelSeed, 0, LevelWholeRange);
    TerrainFlattenTarget target;
    target.isSloped = true;
    // 평면 z = 30000 + 7000(x − 6) − 9000(y − 11)이다.
    target.normal = Vec3d(-7000.0, 9000.0, 1.0).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
    target.planeDistance = -Dot(target.normal, Vec3d(6.0, 11.0, 30000.0));
    const TerrainFlattenMode modes[] = {TerrainFlattenMode::Both, TerrainFlattenMode::Raise,
                                        TerrainFlattenMode::Lower};
    bool wentOutside = false;
    for (const TerrainFlattenMode mode : modes) {
        TerrainFlattenRule rule;
        rule.mode = mode;
        TerrainHeightGrid flat = SculptCopy(before);
        TerrainSculpt::Flatten(brush, 0.8f, rule, target, flat);
        CHECK(SculptMatches(
            brush, before, flat, 2, [&](int32 x, int32 y, float value, int32 height) noexcept {
                const double level = 30000.0 + 7000.0 * (x - 6) - 9000.0 * (y - 11);
                wentOutside = wentOutside || level < 0.0 || level > 65535.0;
                const float plane = math::Clamp(static_cast<float>(level), 0.0f, LevelMaxHeight);
                const float amount = value * 0.8f;
                const float difference = static_cast<float>(height) - plane;
                const bool isKept = (mode == TerrainFlattenMode::Raise && difference >= 0.0f) ||
                                    (mode == TerrainFlattenMode::Lower && difference <= 0.0f);
                // 세기를 두 번 곱한다.
                return isKept ? height
                              : static_cast<int32>(static_cast<float>(height) -
                                                   difference * amount * amount);
            }));
    }

    CHECK(wentOutside);
}

TEST(Terrain_FlattenInterval) {
    const TerrainBrushValues brush = SculptRoundBrush();
    const TerrainHeightGrid before = SculptRandomGrid(LevelSeed, 30000, 5000);
    TerrainFlattenRule rule;
    rule.mode = TerrainFlattenMode::Interval;
    rule.scaleZ = 80.0;
    rule.originZ = 350.0;
    const TerrainFlattenTarget target = TerrainFlattenTarget::FromHeight(LevelTarget);
    const float intervals[] = {1000.0f, 0.0f};
    for (const float interval : intervals) {
        rule.interval = interval;
        const float used = interval > 0.0f ? interval : 1.0f;
        const float stepped = math::Floor(LevelToWorld(LevelTarget, rule) / used + 0.5f) * used;
        // 세기는 쓰지 않는다.
        TerrainHeightGrid flat = SculptCopy(before);
        TerrainSculpt::Flatten(brush, 0.1f, rule, target, flat);
        CHECK(SculptMatches(
            brush, before, flat, 1, [&](int32, int32, float value, int32 height) noexcept {
                return LevelFromWorld(LevelLerp(LevelToWorld(height, rule), stepped, value), rule);
            }));
    }

    // scale이 0이면 World 높이를 되돌릴 수 없어 그대로다.
    rule.scaleZ = 0.0;
    TerrainHeightGrid kept = SculptCopy(before);
    TerrainSculpt::Flatten(brush, 1.0f, rule, target, kept);
    CHECK(SculptSameGrid(kept, before));
}

TEST(Terrain_FlattenTerrace) {
    const TerrainBrushValues brush = SculptRoundBrush();
    const TerrainHeightGrid before = SculptRandomGrid(LevelSeed, 30000, 5000);
    TerrainFlattenRule rule;
    rule.mode = TerrainFlattenMode::Terrace;
    rule.interval = 700.0f;
    rule.scaleZ = 100.0;
    rule.originZ = -40.0;
    const TerrainFlattenTarget target = TerrainFlattenTarget::FromHeight(0);
    const float smoothnesses[] = {0.0001f, 0.25f, 1.0f};
    for (const float smoothness : smoothnesses) {
        rule.smoothness = smoothness;
        TerrainHeightGrid flat = SculptCopy(before);
        TerrainSculpt::Flatten(brush, 1.0f, rule, target, flat);
        CHECK(SculptMatches(
            brush, before, flat, 1, [&](int32, int32, float value, int32 height) noexcept {
                const float world = LevelToWorld(height, rule);
                const float base = math::Floor(world / rule.interval);
                const float phase = world / rule.interval - base;
                const float mirrored = phase > 0.5f ? 1.0f - phase : phase;
                const float curve =
                    platform::PlatformMath::Pow(mirrored * 2.0f, 1.0f / smoothness) * 0.5f;
                const float rise = phase > 0.5f ? 1.0f - curve : curve;
                return LevelFromWorld(LevelLerp(world, (base + rise) * rule.interval, value), rule);
            }));
    }

    // 붓 값이 1인 정점은 간격의 배수 높이에 놓인다(가장 날카로울 때).
    rule.smoothness = 0.0001f;
    TerrainHeightGrid flat = SculptCopy(before);
    TerrainSculpt::Flatten(brush, 1.0f, rule, target, flat);
    const float level = LevelToWorld(flat.At(6, 12), rule) / rule.interval;
    CHECK(math::Abs(level - math::Floor(level + 0.5f)) < 0.01f);
}

} // namespace rocks::test::terrain_sculpt::flatten_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
