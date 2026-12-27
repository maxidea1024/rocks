// 붓 값의 한 걸음과 도구 테이블 시험이다(Docs/Design/Terrain 8.9.3절): 비율과 최소량, 끝 값, 탭과
// 도구의 짝.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

#include "../Private/Tools/TerrainBrushSizing.h"
#include "../Private/Tools/TerrainToolTable.h"

namespace rocks::test::terrain_editor::brush_sizing_tests_file {

namespace {

bool IsNearly(float left, float right) noexcept {
    return math::Abs(left - right) <= 1.0e-4f * math::Max(math::Abs(right), 1.0f);
}

} // namespace

TEST(TerrainBrushSizing_Radius) {
    constexpr float Most = 8192.0f;
    CHECK(IsNearly(TerrainBrushSizing::Radius(1000.0f, true, Most), 1050.0f));
    CHECK(IsNearly(TerrainBrushSizing::Radius(1000.0f, false, Most), 950.0f));
    // 5 %가 1 cm보다 작으면 1 cm다.
    CHECK(IsNearly(TerrainBrushSizing::Radius(12.0f, true, Most), 13.0f));
    CHECK(IsNearly(TerrainBrushSizing::Radius(12.0f, false, Most), 11.0f));
    // 끝에서 멈추고, 손으로 넣은 범위 밖의 값은 끝으로 온다.
    CHECK(TerrainBrushSizing::Radius(8000.0f, true, Most) == Most);
    CHECK(TerrainBrushSizing::Radius(60000.0f, true, Most) == Most);
    CHECK(TerrainBrushSizing::Radius(10.0f, false, Most) == TerrainBrushSizing::MinRadius);
    CHECK(TerrainBrushSizing::Radius(2.0f, false, Most) == TerrainBrushSizing::MinRadius);
    CHECK(TerrainBrushSizing::Radius(50.0f, true, 1.0f) == TerrainBrushSizing::MinRadius);
}

TEST(TerrainBrushSizing_FalloffAndStrength) {
    CHECK(IsNearly(TerrainBrushSizing::Falloff(0.5f, true), 0.55f));
    CHECK(IsNearly(TerrainBrushSizing::Falloff(0.5f, false), 0.45f));
    CHECK(TerrainBrushSizing::Falloff(0.98f, true) == 1.0f);
    CHECK(TerrainBrushSizing::Falloff(0.02f, false) == 0.0f);
    CHECK(IsNearly(TerrainBrushSizing::Strength(0.3f, true), 0.35f));
    CHECK(IsNearly(TerrainBrushSizing::Strength(4.0f, true), 4.2f));
    CHECK(IsNearly(TerrainBrushSizing::Strength(4.0f, false), 3.8f));
    CHECK(TerrainBrushSizing::Strength(9.9f, true) == 10.0f);
    CHECK(TerrainBrushSizing::Strength(0.03f, false) == TerrainBrushSizing::MinStrength);
}

TEST(TerrainBrushSizing_Rotation) {
    CHECK(TerrainBrushSizing::Rotation(0.0f, true) == 10.0f);
    CHECK(TerrainBrushSizing::Rotation(0.0f, false) == -10.0f);
    CHECK(TerrainBrushSizing::Rotation(175.0f, true) == 180.0f);
    CHECK(TerrainBrushSizing::Rotation(-175.0f, false) == -180.0f);
    CHECK(TerrainBrushSizing::Rotation(180.0f, true) == 180.0f);
    // 손으로 넣은 범위 밖의 값은 안쪽으로만 간다.
    CHECK(TerrainBrushSizing::Rotation(300.0f, true) == 300.0f);
    CHECK(TerrainBrushSizing::Rotation(300.0f, false) == 290.0f);
    CHECK(TerrainBrushSizing::Rotation(-300.0f, false) == -300.0f);
    CHECK(TerrainBrushSizing::Rotation(-300.0f, true) == -290.0f);
}

TEST(TerrainBrushSizing_RampWidth) {
    CHECK(TerrainBrushSizing::RampWidth(2000.0f, true) == 2100.0f);
    CHECK(TerrainBrushSizing::RampWidth(2000.0f, false) == 1900.0f);
    // 적어도 1 cm 바꾸고 정수로 맞춘다.
    CHECK(TerrainBrushSizing::RampWidth(10.0f, true) == 11.0f);
    CHECK(TerrainBrushSizing::RampWidth(10.0f, false) == 9.0f);
    CHECK(TerrainBrushSizing::RampWidth(60.0f, true) == 63.0f);
    CHECK(TerrainBrushSizing::RampWidth(1.0f, false) == TerrainBrushSizing::MinRampWidth);
    CHECK(TerrainBrushSizing::RampWidth(8000.0f, true) == TerrainBrushSizing::MaxRampWidth);
    // 손으로 넣은 큰 값은 키우는 키로 줄지 않는다.
    CHECK(TerrainBrushSizing::RampWidth(20000.0f, true) == 20000.0f);
    CHECK(TerrainBrushSizing::RampWidth(20000.0f, false) == TerrainBrushSizing::MaxRampWidth);
}

TEST(TerrainBrushSizing_ToolTable) {
    for (const TerrainToolMode mode :
         {TerrainToolMode::Manage, TerrainToolMode::Sculpt, TerrainToolMode::Paint}) {
        const Span<const TerrainToolKind> tools = TerrainToolsOf(mode);
        CHECK(!tools.IsEmpty());
        for (const TerrainToolKind kind : tools) {
            CHECK(TerrainToolModeOf(kind) == mode);
            // 경사로는 점 둘로, Mirror는 선 하나로 만들어 붓이 없다.
            const bool hasBrush = mode != TerrainToolMode::Manage &&
                                  kind != TerrainToolKind::Ramp && kind != TerrainToolKind::Mirror;
            // 붙이기는 칠도 고친다.
            const bool isHeight = hasBrush && mode == TerrainToolMode::Sculpt &&
                                  kind != TerrainToolKind::Visibility &&
                                  kind != TerrainToolKind::Mask &&
                                  kind != TerrainToolKind::CopyPaste;
            CHECK(TerrainSculptToolOf(kind).HasValue() == isHeight);
            CHECK(TerrainPaintToolOf(kind).HasValue() ==
                  (mode == TerrainToolMode::Paint && !IsTerrainMaskTool(kind)));
            // 구멍은 있거나 없으므로 세기가 없다.
            const bool hasStrength = hasBrush && kind != TerrainToolKind::Visibility;
            CHECK(UsesTerrainBrushStrength(kind) == hasStrength);
            CHECK(ShowsTerrainRegionMask(kind) == hasStrength);
            // 처음 붓은 Circle이라 붓을 쓰는 도구는 모두 그것을 쓸 수 있다.
            const Span<const TerrainBrushKind> brushes = TerrainBrushesOf(kind);
            CHECK(brushes.IsEmpty() == !hasBrush);
            CHECK(brushes.IsEmpty() || brushes[0] == TerrainBrushKind::Circle);
        }
    }

    CHECK(*TerrainSculptToolOf(TerrainToolKind::Flatten) == TerrainSculptTool::Flatten);
    CHECK(TerrainBrushesOf(TerrainToolKind::Sculpt).Size() == TerrainBrushKindCount - 1);
    CHECK(TerrainBrushesOf(TerrainToolKind::Erase).Size() == 1);
    const Span<const TerrainBrushKind> paste = TerrainBrushesOf(TerrainToolKind::CopyPaste);
    REQUIRE(paste.Size() == 4);
    CHECK(paste[3] == TerrainBrushKind::Region);
    for (const TerrainToolKind kind :
         {TerrainToolKind::Smooth, TerrainToolKind::Flatten, TerrainToolKind::Erosion,
          TerrainToolKind::HydroErosion, TerrainToolKind::Noise, TerrainToolKind::Visibility,
          TerrainToolKind::Mask, TerrainToolKind::PaintSmooth, TerrainToolKind::PaintFlatten,
          TerrainToolKind::PaintNoise, TerrainToolKind::PaintMask}) {
        CHECK(TerrainBrushesOf(kind).Size() == 3);
        for (const TerrainBrushKind brush : TerrainBrushesOf(kind)) {
            CHECK(brush != TerrainBrushKind::Component);
        }
    }

    CHECK(TerrainBrushesOf(TerrainToolKind::Paint).Size() == TerrainBrushKindCount - 1);
    CHECK(*TerrainPaintToolOf(TerrainToolKind::PaintFlatten) == TerrainPaintTool::Flatten);
    CHECK(TerrainSculptTitle(TerrainSculptTool::Noise) == StringView("Terrain Editing: Noise"));
    CHECK(TerrainPaintTitle(TerrainPaintTool::Paint) == StringView("Terrain Editing: Paint"));
}

} // namespace rocks::test::terrain_editor::brush_sizing_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
