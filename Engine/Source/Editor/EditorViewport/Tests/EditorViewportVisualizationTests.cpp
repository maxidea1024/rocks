#include <EditorViewport/EditorViewportVisualization.h>

#include <TestSupport/Test.h>

// viewport 시각화 메뉴의 시험이다(Docs/Design/Polyte 6.5.4절).

using namespace rocks;

namespace editor_viewport_visualization_tests_file {

using editor::EditorViewportVisualization;
using editor::EditorViewportVisualizationItem;
using editor::EditorViewportVisualizationKind;
using editor::EditorViewportVisualizationMenu;
using editor::FindEditorViewportVisualization;

uint32 LastValueOf(EditorViewportVisualizationKind kind) noexcept {
    switch (kind) {
    case EditorViewportVisualizationKind::DistanceField:
        return render::LastDistanceFieldVisualization;
    case EditorViewportVisualizationKind::Radia:
        return render::LastRadiaVisualization;
    case EditorViewportVisualizationKind::Polyte:
        return render::LastPolyteVisualization;
    case EditorViewportVisualizationKind::Layered:
        return render::LastLayeredVisualization;
    case EditorViewportVisualizationKind::RayScene:
        return render::LastRaySceneVisualization;
    case EditorViewportVisualizationKind::VirtualShadow:
        return render::LastVirtualShadowVisualization;
    default:
        return 0;
    }
}

// 렌더러에 있는 종류는 모두 메뉴에 한 번씩 있다.
TEST(EditorViewport_VisualizationMenusListEveryMode) {
    const auto menus = editor::EditorViewportVisualizationMenus();
    CHECK(menus.Size() == 6);
    for (const EditorViewportVisualizationMenu& menu : menus) {
        const uint32 last = LastValueOf(menu.kind);
        CHECK(last > 0 && menu.items.Size() == last);
        for (uint32 value = 1; value <= last; ++value) {
            const EditorViewportVisualization visualization{menu.kind, static_cast<uint8>(value)};
            uint32 count = 0;
            for (const EditorViewportVisualizationItem& item : menu.items) {
                count += item.visualization == visualization ? 1u : 0u;
            }

            CHECK(count == 1);
            CHECK(FindEditorViewportVisualization(visualization) != nullptr);
        }

        CHECK(FindEditorViewportVisualization({menu.kind, static_cast<uint8>(last + 1)}) ==
              nullptr);
        CHECK(FindEditorViewportVisualization({menu.kind, 0}) == nullptr);
    }

    CHECK(FindEditorViewportVisualization({}) == nullptr);
}

// 고른 기능의 칸만 차고, 앞의 값은 남지 않는다.
TEST(EditorViewport_VisualizationFillsOneField) {
    render::ViewDesc view;
    editor::ApplyEditorViewportVisualization(
        EditorViewportVisualization::Of(render::PolyteVisualization::Clusters), view);
    CHECK(view.polyteVisualization == render::PolyteVisualization::Clusters);
    CHECK(view.radiaVisualization == render::RadiaVisualization::None);
    editor::ApplyEditorViewportVisualization(
        EditorViewportVisualization::Of(render::RadiaVisualization::CardPlacement), view);
    CHECK(view.polyteVisualization == render::PolyteVisualization::None);
    CHECK(view.radiaVisualization == render::RadiaVisualization::CardPlacement);
    editor::ApplyEditorViewportVisualization(
        EditorViewportVisualization::Of(render::DistanceFieldVisualization::Global), view);
    CHECK(view.radiaVisualization == render::RadiaVisualization::None);
    CHECK(view.distanceFieldVisualization == render::DistanceFieldVisualization::Global);
    editor::ApplyEditorViewportVisualization(
        EditorViewportVisualization::Of(render::LayeredVisualization::ByteCount), view);
    CHECK(view.distanceFieldVisualization == render::DistanceFieldVisualization::None);
    CHECK(view.layeredVisualization == render::LayeredVisualization::ByteCount);
    editor::ApplyEditorViewportVisualization(
        EditorViewportVisualization::Of(render::RaySceneVisualization::Instances), view);
    CHECK(view.layeredVisualization == render::LayeredVisualization::None);
    CHECK(view.raySceneVisualization == render::RaySceneVisualization::Instances);
    editor::ApplyEditorViewportVisualization(
        EditorViewportVisualization::Of(render::VirtualShadowVisualization::Cache), view);
    CHECK(view.raySceneVisualization == render::RaySceneVisualization::None);
    CHECK(view.virtualShadowVisualization == render::VirtualShadowVisualization::Cache);
    editor::ApplyEditorViewportVisualization({}, view);
    CHECK(view.virtualShadowVisualization == render::VirtualShadowVisualization::None);
    CHECK(EditorViewportVisualization::Of(render::PolyteVisualization::None).IsNone());
    CHECK(
        EditorViewportVisualization::Of(render::LayeredVisualization::Properties).FollowsPointer());
    CHECK(
        !EditorViewportVisualization::Of(render::LayeredVisualization::Closures).FollowsPointer());
    CHECK(
        !EditorViewportVisualization::Of(render::PolyteVisualization::Triangles).FollowsPointer());
}

} // namespace editor_viewport_visualization_tests_file
