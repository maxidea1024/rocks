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

TEST(TerrainBrushSizing_ToolTable) {
    for (const TerrainToolMode mode : {TerrainToolMode::Manage, TerrainToolMode::Sculpt}) {
        const Span<const TerrainToolKind> tools = TerrainToolsOf(mode);
        CHECK(!tools.IsEmpty());
        for (const TerrainToolKind kind : tools) {
            CHECK(TerrainToolModeOf(kind) == mode);
            CHECK(TerrainSculptToolOf(kind).HasValue() == (mode == TerrainToolMode::Sculpt));
        }
    }

    CHECK(*TerrainSculptToolOf(TerrainToolKind::Flatten) == TerrainSculptTool::Flatten);
    CHECK(TerrainSculptTitle(TerrainSculptTool::Noise) == StringView("Terrain Editing: Noise"));
}

} // namespace rocks::test::terrain_editor::brush_sizing_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
