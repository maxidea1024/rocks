#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../GraphView/Tests/GraphViewTestShaper.h"
#include "../Private/ControlPatchCurveChart.h"
#include "../Private/ControlPatchInputState.h"

#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <ToolElements/Charts/XYChart.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>

// Patch 곡선 차트의 까닭 글자 시험이다(Docs/Design/AudioSystem 3.65.4절): 찾지 못한 버스·매개변수·
// 외부 곡선과 범위 밖 매개변수.
namespace control_patch_curve_chart_tests_file {

using namespace rocks;

constexpr Vec2 Area{300.0f, 200.0f};

struct ChartScene {
    ChartScene() noexcept : app(allocator), curve(allocator), state(allocator) {
        auto shaper = SharedPtr<editor::test::GraphViewTestShaper>::TryMake(allocator, allocator);
        auto root = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        REQUIRE(shaper && root);
        REQUIRE(curve.Initialize(SharedPtr<ui::TextShaper>(shaper.Value())));
        REQUIRE(root.Value()->TryAddChild(curve.Chart()));
        app.SetRoot(root.Value());
    }

    void Show() noexcept {
        curve.Show(state);
        REQUIRE(app.UpdatePaintCache(ui::Geometry::Root(Area, {}), 1));
    }

    bool Reads(StringView text) const noexcept {
        String shown(allocator);
        return curve.Chart()->GetAccessibleText(shown).IsOk() &&
               shown.View().Contains(text, StringComparison::CaseSensitive);
    }

    // 곡선 대신 까닭 text가 보이는가(비면 곡선이 보이는가).
    bool Explains(StringView text) const noexcept {
        const ui::TextLabel* label = curve.Chart()->NoDataLabel();
        return text.IsEmpty()
                   ? label == nullptr && !curve.Points().IsEmpty()
                   : label != nullptr && label->GetText() == text && curve.Points().IsEmpty();
    }

    mutable SystemAllocator allocator;
    ui::Application app;
    editor::ControlPatchCurveChart curve;
    editor::ControlPatchInputState state;
};

TEST(EditorAudio_ControlPatchChartExplainsMissing) {
    ChartScene scene;
    scene.Show();
    CHECK(scene.Explains(""));
    CHECK(scene.Reads("Bus (Unset): Normalized to Normalized"));

    // 버스만 없으면 곡선은 그대로다.
    scene.state.bus = editor::ControlReferenceState::Missing;
    scene.Show();
    CHECK(scene.Explains(""));
    CHECK(scene.Reads("Bus (Not Found): Normalized to Normalized"));

    scene.state.input.state = editor::ControlReferenceState::Missing;
    scene.Show();
    CHECK(scene.Explains("No curve: a parameter was not found"));
    CHECK(scene.Reads("Bus (Not Found): Parameter (Not Found) to Normalized"));

    scene.state.input.state = editor::ControlReferenceState::Unset;
    scene.state.output.state = editor::ControlReferenceState::Missing;
    scene.Show();
    CHECK(scene.Explains("No curve: a parameter was not found"));
    CHECK(scene.Reads("Normalized to Parameter (Not Found)"));

    scene.state.output.state = editor::ControlReferenceState::Unset;
    scene.state.kind = audio::ControlCurveKind::Custom;
    scene.state.customFound = false;
    scene.Show();
    CHECK(scene.Explains("No curve: the external curve was not found"));

    scene.state.kind = audio::ControlCurveKind::Linear;
    scene.state.customFound = true;
    scene.Show();
    CHECK(scene.Explains(""));
}

TEST(EditorAudio_ControlPatchChartExplainsBadParameter) {
    ChartScene scene;
    scene.state.output.values.defaultNormalized = platform::PlatformMath::QuietNaN<float>();
    scene.Show();
    CHECK(scene.Explains("No curve: a setting of a parameter is out of range"));
    // 같은 값을 다시 보여도 그대로다.
    scene.Show();
    CHECK(scene.Explains("No curve: a setting of a parameter is out of range"));
    scene.state.output.values.defaultNormalized = 0.5f;
    scene.Show();
    CHECK(scene.Explains("") && scene.curve.DefaultValue() == 0.5);
}

} // namespace control_patch_curve_chart_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
