#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Viewport/MeshMaterialViews.h"
#include "../Private/Viewport/StaticMeshViewState.h"
#include "../Private/Viewport/StaticMeshViewTool.h"
#include "MeshPreviewTestSupport.h"

#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorViewportView.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Material/EngineMaterialIds.h>
#include <Material/Material.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

// 미리보기 메시의 머티리얼을 바꾸는 보기의 시험이다(Docs/Design/MeshEditor 21.4절).
namespace mesh_material_views_tests_file {

using namespace rocks;
using namespace mesh_details_test;
using namespace mesh_preview_test;
using editor::MeshMaterialTarget;
using editor::MeshMaterialViews;
using editor::StaticMeshView;

namespace {

// 로드한 메시를 흉내 내는 handle이다. 보기는 같은지만 본다.
constexpr ObjectHandle FirstMesh{1, 11, 1};
constexpr ObjectHandle SecondMesh{1, 12, 1};

// 정점 색 머티리얼을 쓰는 override 수다. 다른 값이 섞였으면 −1이다.
int32 VertexColorSlots(World& world, ObjectHandle component) noexcept {
    auto read = world.With<StaticMeshComponent>(component, [](StaticMeshComponent& mesh) noexcept {
        const auto count = static_cast<int32>(mesh.NumOverrideMaterials());
        for (int32 slot = 0; slot < count; ++slot) {
            if (mesh.OverrideMaterial(slot)->asset != EngineVertexColorMaterialId) {
                return -1;
            }
        }

        return count;
    });
    return read ? read.Value() : -1;
}

} // namespace

// 메시가 로드되면 모든 슬롯을 바꾸고, 새 메시를 따르고, 끄면 override가 남지 않는다.
TEST(MeshMaterialViews_VertexColors) {
    Scene scene;
    REQUIRE(scene.ready);
    PreviewWorlds worlds;
    REQUIRE(worlds.registered);
    PreviewWindow bench(scene, MeshEditorKind::Static, &worlds);
    REQUIRE(bench.window && bench.window->Preview()->HasScene());
    World& world = *worlds.last;
    MeshMaterialTarget target{.component = bench.window->Preview()->Component()};
    MeshMaterialViews views(scene.allocator);

    // 꺼져 있거나 로드 전이면 그대로다.
    CHECK(!views.Update(world, target, false) && !views.Update(world, target, true));
    CHECK(VertexColorSlots(world, target.component) == 0);

    target.mesh = FirstMesh;
    target.slots = 3;
    CHECK(views.Update(world, target, true));
    CHECK(VertexColorSlots(world, target.component) == 3);
    CHECK(!views.Update(world, target, true));

    // 슬롯이 준 메시다.
    target.mesh = SecondMesh;
    target.slots = 2;
    CHECK(views.Update(world, target, true));
    CHECK(VertexColorSlots(world, target.component) == 2);

    // 다시 쿠킹하는 동안에도 끌 수 있다.
    target.mesh = {};
    CHECK(!views.Update(world, target, true));
    CHECK(views.Update(world, target, false) && !views.Update(world, target, false));
    CHECK(VertexColorSlots(world, target.component) == 0);
}

// 컴포넌트가 바꿀 수 있는 수를 넘는 슬롯은 제 머티리얼로 남는다.
TEST(MeshMaterialViews_SlotLimit) {
    Scene scene;
    REQUIRE(scene.ready);
    PreviewWorlds worlds;
    REQUIRE(worlds.registered);
    PreviewWindow bench(scene, MeshEditorKind::Static, &worlds);
    REQUIRE(bench.window && bench.window->Preview()->HasScene());
    MeshMaterialViews views(scene.allocator);
    const MeshMaterialTarget target{.component = bench.window->Preview()->Component(),
                                    .mesh = FirstMesh,
                                    .slots = ComponentMaterialSlotCount + 1};
    CHECK(views.Update(*worlds.last, target, true));
    CHECK(VertexColorSlots(*worlds.last, target.component) ==
          static_cast<int32>(ComponentMaterialSlotCount));
    CHECK(!views.Update(*worlds.last, target, true));
}

// 보기를 켜면 창이 조명과 배경을 끄고, 사용자가 고른 값은 그대로 둔다.
TEST(MeshMaterialViews_WindowHidesLightingAndBackdrop) {
    Scene scene;
    REQUIRE(scene.ready);
    PreviewWorlds worlds;
    REQUIRE(worlds.registered);
    PreviewWindow bench(scene, MeshEditorKind::Static, &worlds);
    REQUIRE(bench.window && bench.window->Preview()->HasScene());
    REQUIRE(bench.window->ViewTool() != nullptr);
    const editor::EditorPreviewScene& preview = *bench.window->Preview()->Scene();
    const editor::EditorViewportView& view = bench.Viewport()->View();
    worlds.Frame();
    CHECK(!preview.IsBackdropHidden() && !view.IsUnlitOverridden());

    bench.window->ViewTool()->Views().Toggle(StaticMeshView::VertexColors);
    worlds.Frame();
    CHECK(preview.IsBackdropHidden() && view.IsUnlitOverridden());
    CHECK(preview.IsFloorVisible() && preview.IsEnvironmentVisible());
    CHECK(view.ViewMode() == render::RenderViewMode::Lit);

    bench.window->ViewTool()->Views().Toggle(StaticMeshView::VertexColors);
    worlds.Frame();
    CHECK(!preview.IsBackdropHidden() && !view.IsUnlitOverridden());
}

} // namespace mesh_material_views_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
