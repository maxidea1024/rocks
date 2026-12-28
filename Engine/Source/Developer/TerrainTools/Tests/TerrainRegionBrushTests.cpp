// 선택 영역을 칠하는 붓의 시험이다(Docs/Design/Terrain 8.9.6절 — 에디터 데이터 빌드): 더하고 빼는
// 식, 0과 1에서 자르기, mask 설정, 빈 칸, 달라지지 않는 때, 거부.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/World/TerrainSelection.h>
#include <TerrainTools/Brush/TerrainBrushPosition.h>
#include <TerrainTools/World/TerrainRegionBrush.h>
#include <TerrainTools/World/TerrainRegionChange.h>
#include <TerrainTools/World/TerrainSculptValues.h>
#include <TerrainTools/World/TerrainStrokeBrush.h>
#include <TestSupport/Test.h>

#include "TerrainSculptWorldTestSupport.h"

namespace rocks::test::terrain_sculpt_world::region_brush_tests_file {

namespace {

constexpr float RegionTolerance = 1.0e-5f;

// 반경 두 정점이고 감쇠가 없다. 원 안의 붓 값은 모두 1이다.
TerrainSculptValues RegionValues(float strength) noexcept {
    TerrainSculptValues values;
    values.brushRadius = 200.0f;
    values.brushFalloff = 0.0f;
    values.strength = strength;
    return values;
}

struct RegionScene : SculptScene {
    RegionScene(int32 countX, int32 countY) noexcept : SculptScene(countX, countY, false) {
        selection = ready ? Subsystem().FindSelection(guid) : nullptr;
        ready = selection != nullptr;
    }

    bool Evaluate(const TerrainSculptValues& values, Vec2d position, bool isInverted) noexcept {
        const TerrainBrushPosition positions[] = {{position, isInverted}};
        return EvaluateTerrainRegion(GetWorld(), guid, values, TerrainStrokeBrush{}, positions,
                                     change)
            .IsOk();
    }

    // 만든 값을 선택에 쓴다.
    bool Write() noexcept {
        const IntVec2 last(change.rect.max.x - 1, change.rect.max.y - 1);
        return selection->WriteRegion(change.rect.min, last, change.values.View()).IsOk();
    }

    float At(int32 x, int32 y) noexcept {
        float value[1] = {-1.0f};
        CHECK(selection->ReadRegion(IntVec2(x, y), IntVec2(x, y), value));
        return value[0];
    }

    TerrainSelection* selection = nullptr;
    TerrainRegionChange change;
};

bool IsRegionNear(float left, float right) noexcept {
    return math::Abs(left - right) <= RegionTolerance;
}

} // namespace

// 붓 값 × 세기를 더하고 빼며 0과 1에서 자른다. 선택은 쓸 때까지 그대로다.
TEST(Terrain_RegionBrushAddsAndErases) {
    RegionScene scene(2, 2);
    REQUIRE(scene.ready);
    const TerrainSculptValues values = RegionValues(0.4f);
    const Vec2d center(7.0, 5.0);
    const uint64 start = scene.selection->Revision();
    for (int32 step = 1; step <= 3; ++step) {
        REQUIRE(scene.Evaluate(values, center, false));
        REQUIRE(!scene.change.IsEmpty());
        REQUIRE(scene.Write());
        const float expected = math::Min(0.4f * static_cast<float>(step), 1.0f);
        CHECK(IsRegionNear(scene.At(7, 5), expected));
        CHECK(IsRegionNear(scene.At(8, 6), expected));
        CHECK(scene.At(9, 7) == 0.0f && scene.At(3, 5) == 0.0f);
        CHECK(scene.selection->Revision() == start + static_cast<uint64>(step));
    }

    CHECK(scene.At(7, 5) == 1.0f);
    // 이미 1이면 달라지는 정점이 없다.
    REQUIRE(scene.Evaluate(values, center, false));
    CHECK(scene.change.IsEmpty() && scene.change.rect.IsEmpty());

    REQUIRE(scene.Evaluate(values, center, true));
    CHECK(scene.At(7, 5) == 1.0f);
    REQUIRE(scene.Write());
    CHECK(IsRegionNear(scene.At(7, 5), 0.6f));
    REQUIRE(scene.Evaluate(RegionValues(1.0f), center, true));
    REQUIRE(scene.Write());
    CHECK(scene.At(7, 5) == 0.0f && !scene.selection->HasAnyRegion());
    REQUIRE(scene.Evaluate(values, center, true));
    CHECK(scene.change.IsEmpty());
    CHECK(scene.logs.ToolErrors() == 0);
}

// 펜 압력은 세기에 곱한다.
TEST(Terrain_RegionBrushPressure) {
    RegionScene scene(2, 2);
    REQUIRE(scene.ready);
    const TerrainBrushPosition positions[] = {
        {.position = Vec2d(7.0, 5.0), .isInverted = false, .pressure = 0.5f}};
    REQUIRE(EvaluateTerrainRegion(scene.GetWorld(), scene.guid, RegionValues(0.4f),
                                  TerrainStrokeBrush{}, positions, scene.change));
    REQUIRE(scene.Write());
    CHECK(IsRegionNear(scene.At(7, 5), 0.2f));
}

// 칠한 만큼 지우면 float의 오차가 남지 않고 영역이 없어진다.
TEST(Terrain_RegionBrushErasesResidue) {
    constexpr int32 Strokes = 7;
    RegionScene scene(2, 2);
    REQUIRE(scene.ready);
    TerrainSculptValues values = RegionValues(0.1f);
    values.brushFalloff = 0.7f;
    const Vec2d center(6.6, 5.3);
    for (const bool isInverted : {false, true}) {
        for (int32 step = 0; step < Strokes; ++step) {
            REQUIRE(scene.Evaluate(values, center, isInverted));
            REQUIRE(!scene.change.IsEmpty());
            REQUIRE(scene.Write());
        }

        CHECK(scene.selection->HasAnyRegion() == !isInverted);
    }
}

// 달라지는 정점만 덮는 사각형이고, 그 안에서 그대로인 정점은 지금 값을 갖는다.
TEST(Terrain_RegionBrushRect) {
    RegionScene scene(2, 2);
    REQUIRE(scene.ready);
    const float held[] = {0.75f};
    // 붓 사각형의 모서리지만 원 밖이다.
    REQUIRE(scene.selection->WriteRegion(IntVec2(3, 3), IntVec2(3, 3), held));
    REQUIRE(scene.Evaluate(RegionValues(0.5f), Vec2d(4.5, 4.5), false));
    REQUIRE((scene.change.rect == IntRect(IntVec2(3, 3), IntVec2(7, 7))));
    REQUIRE(scene.change.values.Size() == 16);
    CHECK(scene.change.values[0] == 0.75f);
    CHECK(IsRegionNear(scene.change.values[1], 0.5f));
    CHECK(IsRegionNear(scene.change.values[4], 0.5f));
    CHECK(scene.change.values[15] == 0.0f);
}

// 자기 값을 고치므로 영역 mask 설정은 결과를 바꾸지 않는다.
TEST(Terrain_RegionBrushIgnoresMask) {
    RegionScene scene(2, 2);
    REQUIRE(scene.ready);
    const float held[] = {0.25f};
    REQUIRE(scene.selection->WriteRegion(IntVec2(5, 5), IntVec2(5, 5), held));
    struct Case {
        bool uses;
        bool inverts;
    };

    const Case cases[] = {{false, false}, {true, false}, {true, true}};
    for (const Case& entry : cases) {
        TerrainSculptValues values = RegionValues(0.5f);
        values.usesRegion = entry.uses;
        values.invertsRegion = entry.inverts;
        REQUIRE(scene.Evaluate(values, Vec2d(5.0, 5.0), false));
        const IntRect& rect = scene.change.rect;
        const usize center =
            static_cast<usize>(5 - rect.min.y) * static_cast<usize>(rect.max.x - rect.min.x) +
            static_cast<usize>(5 - rect.min.x);
        REQUIRE(center + 1 < scene.change.values.Size());
        CHECK(IsRegionNear(scene.change.values[center], 0.75f));
        CHECK(IsRegionNear(scene.change.values[center + 1], 0.5f));
    }
}

TEST(Terrain_RegionBrushMissingComponent) {
    RegionScene scene(3, 3);
    REQUIRE(scene.ready);
    REQUIRE(scene.RemoveComponent(IntVec2(1, 1)));
    REQUIRE(scene.Evaluate(RegionValues(1.0f), Vec2d(10.5, 10.5), false));
    CHECK(scene.change.IsEmpty());
    // 경계 줄 x = 7은 왼쪽 이웃의 것이다.
    REQUIRE(scene.Evaluate(RegionValues(1.0f), Vec2d(8.0, 10.0), false));
    REQUIRE(!scene.change.IsEmpty());
    CHECK(scene.change.rect.max.x == 8);
    REQUIRE(scene.Write());
    CHECK(scene.At(7, 10) == 1.0f && scene.At(8, 10) == 0.0f);
}

TEST(Terrain_RegionBrushRefuses) {
    RegionScene scene(1, 1);
    REQUIRE(scene.ready);
    REQUIRE(scene.Evaluate(RegionValues(1.0f), Vec2d(3.0, 3.0), false));
    REQUIRE(!scene.change.IsEmpty());
    TerrainSculptValues broken = RegionValues(1.0f);
    broken.brushRadius = -1.0f;
    CHECK(!scene.Evaluate(broken, Vec2d(3.0, 3.0), false));
    CHECK(scene.change.IsEmpty() && scene.change.rect.IsEmpty());
    const TerrainBrushPosition positions[] = {{Vec2d(3.0, 3.0), false}};
    auto unknown = EvaluateTerrainRegion(scene.GetWorld(), Guid{3, 4}, RegionValues(1.0f),
                                         TerrainStrokeBrush{}, positions, scene.change);
    REQUIRE(!unknown);
    CHECK(unknown.Error() == ErrorCode::NotFound);

    // 잠긴 edit layer는 상관없다.
    REQUIRE(SetTerrainEditLayerLocked(scene.GetWorld(), scene.owner, scene.base, true));
    REQUIRE(scene.Evaluate(RegionValues(1.0f), Vec2d(3.0, 3.0), false));
    CHECK(!scene.change.IsEmpty());
}

} // namespace rocks::test::terrain_sculpt_world::region_brush_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
