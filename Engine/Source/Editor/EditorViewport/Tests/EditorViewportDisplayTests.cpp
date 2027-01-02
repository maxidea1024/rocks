#include <EditorViewport/EditorViewportDisplay.h>
#include <EditorViewport/EditorViewportShowFlags.h>
#include <TestSupport/Test.h>

// viewport 표시 값 시험이다(Docs/Design/RocksStrata 37.20절): 표시 항목마다 view의 자기 칸 하나만
// 끔, 켠 항목이 view의 꺼진 칸을 켜지 않음, 보기 모드와 시각화가 서로를 끔, 잘못된 값, 바뀔 때만
// 알림, 처음으로 돌리기.
namespace editor_viewport_display_tests_file {

using namespace rocks;
using editor::EditorViewportDisplayState;
using editor::EditorViewportShowFlag;
using editor::EditorViewportShowFlags;
using editor::EditorViewportVisualization;

// flag가 다루는 view의 칸이다.
bool ShownIn(const render::ViewDesc& view, EditorViewportShowFlag flag) noexcept {
    switch (flag) {
    case EditorViewportShowFlag::ColorGrading:
        return view.colorGrading;
    case EditorViewportShowFlag::DepthOfField:
        return view.depthOfField;
    case EditorViewportShowFlag::EyeAdaptation:
        return view.eyeAdaptation;
    case EditorViewportShowFlag::Grain:
        return view.filmGrain;
    case EditorViewportShowFlag::LensDistortion:
        return view.lensDistortion;
    case EditorViewportShowFlag::LensFlares:
        return view.lensFlares;
    case EditorViewportShowFlag::MotionBlur:
        return view.motionBlur;
    case EditorViewportShowFlag::SceneColorFringe:
        return view.sceneColorFringe;
    case EditorViewportShowFlag::Vignette:
        return view.vignette;
    }

    return false;
}

TEST(EditorViewportDisplay_EachShowFlagHidesOneEffect) {
    const Span<const editor::EditorViewportShowFlagItem> items =
        editor::EditorViewportPostProcessShowFlags();
    REQUIRE(items.Size() == editor::EditorViewportShowFlagCount);
    for (const editor::EditorViewportShowFlagItem& hidden : items) {
        EditorViewportShowFlags flags;
        CHECK(flags.IsShown(hidden.flag));
        flags.Set(hidden.flag, false);
        CHECK(!flags.IsShown(hidden.flag));
        render::ViewDesc view;
        editor::ApplyEditorViewportShowFlags(flags, view);
        for (const editor::EditorViewportShowFlagItem& item : items) {
            CHECK(ShownIn(view, item.flag) == (item.flag != hidden.flag));
        }

        flags.Set(hidden.flag, true);
        CHECK(flags == EditorViewportShowFlags{});
    }

    // 켠 항목은 view에 있던 값을 둔다.
    render::ViewDesc still;
    still.motionBlur = false;
    editor::ApplyEditorViewportShowFlags({}, still);
    CHECK(!still.motionBlur);

    CHECK(!EditorViewportShowFlags::EditorDefaults().IsShown(EditorViewportShowFlag::MotionBlur));
    CHECK(EditorViewportShowFlags::EditorDefaults().IsShown(EditorViewportShowFlag::Vignette));
}

TEST(EditorViewportDisplay_StateReachesTheView) {
    EditorViewportDisplayState display;
    uint32 changes = 0;
    display.SetOnChanged(Delegate<void()>::CreateLambda([&changes]() noexcept { ++changes; }));

    REQUIRE(display.SetViewMode(render::RenderViewMode::Wireframe));
    REQUIRE(display.SetViewMode(render::RenderViewMode::Wireframe));
    CHECK(changes == 1);
    render::ViewDesc view;
    display.Apply(view);
    CHECK(view.viewMode == render::RenderViewMode::Wireframe);

    const EditorViewportVisualization clusters =
        EditorViewportVisualization::Of(render::PolyteVisualization::Clusters);
    REQUIRE(display.SetVisualization(clusters));
    CHECK(changes == 2);
    CHECK(display.ViewMode() == render::RenderViewMode::Lit);
    display.Apply(view);
    CHECK(view.viewMode == render::RenderViewMode::Lit);
    CHECK(view.polyteVisualization == render::PolyteVisualization::Clusters);

    // 같은 Lit을 골라도 시각화는 꺼진다.
    REQUIRE(display.SetViewMode(render::RenderViewMode::Lit));
    CHECK(changes == 3);
    CHECK(display.Visualization().IsNone());
    display.Apply(view);
    CHECK(view.polyteVisualization == render::PolyteVisualization::None);

    CHECK(display.SetViewMode(static_cast<render::RenderViewMode>(render::LastRenderViewMode + 1))
              .Error() == ErrorCode::InvalidArgument);
    CHECK(display
              .SetVisualization(
                  {.kind = editor::EditorViewportVisualizationKind::Polyte, .value = 255})
              .Error() == ErrorCode::InvalidArgument);
    CHECK(changes == 3);

    EditorViewportShowFlags flags;
    flags.Set(EditorViewportShowFlag::Vignette, false);
    display.SetShowFlags(flags);
    display.SetShowFlags(flags);
    CHECK(changes == 4);
    display.Apply(view);
    CHECK(!view.vignette);
    display.UseDefaultShowFlags();
    CHECK(changes == 5);
    CHECK(display.ShowFlags() == EditorViewportShowFlags{});

    REQUIRE(display.SetViewMode(render::RenderViewMode::Unlit));
    display.SetShowFlags(flags);
    display.Reset();
    CHECK(display.ViewMode() == render::RenderViewMode::Lit);
    CHECK(display.ShowFlags() == EditorViewportShowFlags{});
}

// 조명이 있는 모드만 Unlit이 되고 시각화가 빠진다.
TEST(EditorViewportDisplay_WithoutLighting) {
    editor::EditorViewportDisplayMode mode;
    CHECK(mode.WithoutLighting().viewMode == render::RenderViewMode::Unlit);
    REQUIRE(mode.SetVisualization(
        EditorViewportVisualization::Of(render::PolyteVisualization::Clusters)));
    REQUIRE(!mode.visualization.IsNone());
    CHECK(mode.WithoutLighting().viewMode == render::RenderViewMode::Unlit);
    CHECK(mode.WithoutLighting().visualization.IsNone());
    // 고른 값은 그대로다.
    CHECK(mode.viewMode == render::RenderViewMode::Lit && !mode.visualization.IsNone());

    REQUIRE(mode.SetViewMode(render::RenderViewMode::Wireframe));
    CHECK(mode.WithoutLighting().viewMode == render::RenderViewMode::Wireframe);
}

} // namespace editor_viewport_display_tests_file
