#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/MeshEditorAssets.h"
#include "../Private/Viewport/MaterialMaskImage.h"
#include "../Private/Viewport/MeshMaterialMasks.h"
#include "../Private/Viewport/MeshMaterialViews.h"
#include "../Private/Viewport/StaticMeshViewState.h"
#include "../Private/Viewport/StaticMeshViewTool.h"
#include "MeshMaskSceneTestSupport.h"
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
using editor::MeshMaterialMasks;
using editor::MeshMaterialTarget;
using editor::MeshMaterialView;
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
    CHECK(!views.Update(world, target, MeshMaterialView::None, {}) &&
          !views.Update(world, target, MeshMaterialView::VertexColors, {}));
    CHECK(VertexColorSlots(world, target.component) == 0);

    target.mesh = FirstMesh;
    target.slots = 3;
    CHECK(views.Update(world, target, MeshMaterialView::VertexColors, {}));
    CHECK(VertexColorSlots(world, target.component) == 3);
    CHECK(!views.Update(world, target, MeshMaterialView::VertexColors, {}));

    // 슬롯이 준 메시다.
    target.mesh = SecondMesh;
    target.slots = 2;
    CHECK(views.Update(world, target, MeshMaterialView::VertexColors, {}));
    CHECK(VertexColorSlots(world, target.component) == 2);

    // 다시 쿠킹하는 동안에도 끌 수 있다.
    target.mesh = {};
    CHECK(!views.Update(world, target, MeshMaterialView::VertexColors, {}));
    CHECK(views.Update(world, target, MeshMaterialView::None, {}) &&
          !views.Update(world, target, MeshMaterialView::None, {}));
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
    CHECK(views.Update(*worlds.last, target, MeshMaterialView::VertexColors, {}));
    CHECK(VertexColorSlots(*worlds.last, target.component) ==
          static_cast<int32>(ComponentMaterialSlotCount));
    CHECK(!views.Update(*worlds.last, target, MeshMaterialView::VertexColors, {}));
}

// 마스크마다 텍스처와 머티리얼이 하나이고, 마스크가 없는 슬롯은 제 머티리얼이다. 연결이 바뀌면 다시
// 걸고, 끄면 모두 놓는다.
TEST(MeshMaterialViews_Masks) {
    Scene scene;
    REQUIRE(scene.ready);
    PreviewWorlds worlds;
    REQUIRE(worlds.registered);
    NamePool names(scene.allocator);
    REQUIRE(names.Initialize(NamePoolConfig{}));
    worlds.names = &names;
    PreviewWindow bench(scene, MeshEditorKind::Static, &worlds);
    REQUIRE(bench.window && bench.window->Preview()->HasScene());
    World& world = *worlds.last;
    MaskScenes scenes(world);
    REQUIRE(scenes.ready);
    MeshMaterialViews views(scene.allocator);
    const MeshMaterialTarget target{
        .component = bench.window->Preview()->Component(), .mesh = FirstMesh, .slots = 4};
    uint32 reads = 0;
    bool failsRead = false;
    const auto read =
        MeshMaterialViews::ReadMasks::CreateLambda([&](MeshMaterialMasks& out) noexcept {
            ++reads;
            return failsRead ? Result<void>::Failure(ErrorCode::OutOfMemory)
                             : AddTwoMasks(scene.allocator, out);
        });
    const auto materialAt = [&](int32 slot) noexcept {
        auto material = world.With<StaticMeshComponent>(
            target.component,
            [slot](StaticMeshComponent& mesh) noexcept { return mesh.RuntimeMaterial(slot); });
        return material ? material.Value() : RuntimeMaterialId{};
    };

    // 연결이 없으면 조용히 기다린다.
    CHECK(!views.Update(world, target, MeshMaterialView::Masks, read) && reads == 0);

    scenes.terrain.serial = 1;
    CHECK(views.Update(world, target, MeshMaterialView::Masks, read));
    CHECK(reads == 1 && scenes.terrain.live == 2 && scenes.materials.LiveCount() == 2);
    // 슬롯 0과 3은 같은 마스크를 쓰고, 1은 마스크가 없다.
    CHECK(!materialAt(0).IsNull() && materialAt(0) == materialAt(3));
    CHECK(materialAt(1).IsNull() && !materialAt(2).IsNull() && !(materialAt(2) == materialAt(0)));
    const auto* first = scenes.materials.Find(materialAt(0));
    const auto* second = scenes.materials.Find(materialAt(2));
    REQUIRE(first != nullptr && second != nullptr);
    CHECK(first->parent == editor::MaterialMaskViewId && !first->texture.IsNull());
    CHECK(scenes.materials.Vector(*first, names, "MaskSize") ==
          LinearColor(3.0f, 2.0f, 0.0f, 0.0f));
    CHECK(scenes.materials.Vector(*first, names, "AddressModes") ==
          LinearColor(1.0f, 2.0f, 0.0f, 0.0f));
    CHECK(scenes.materials.Vector(*first, names, "UvWeightsA") ==
          LinearColor(0.0f, 1.0f, 0.0f, 0.0f));
    CHECK(scenes.materials.Vector(*first, names, "UvWeightsB") ==
          LinearColor(0.0f, 0.0f, 0.0f, 0.0f));
    CHECK(scenes.materials.Vector(*second, names, "UvWeightsB") ==
          LinearColor(0.0f, 0.0f, 0.0f, 1.0f));
    CHECK(!views.Update(world, target, MeshMaterialView::Masks, read) && reads == 1);

    // 연결이 끊긴 동안은 그대로 두고, 새 연결이 붙으면 다시 만든다. 옛 텍스처는 놓지 않는다.
    scenes.terrain.serial = 0;
    CHECK(!views.Update(world, target, MeshMaterialView::Masks, read));
    scenes.terrain.serial = 2;
    scenes.terrain.live = 0;
    CHECK(views.Update(world, target, MeshMaterialView::Masks, read));
    CHECK(reads == 2 && scenes.terrain.live == 2 && scenes.terrain.removed == 0);
    CHECK(scenes.materials.LiveCount() == 2);

    // 정점 색으로 바꾸면 마스크의 것을 놓는다.
    CHECK(views.Update(world, target, MeshMaterialView::VertexColors, read));
    CHECK(VertexColorSlots(world, target.component) == 4);
    CHECK(scenes.terrain.live == 0 && scenes.materials.LiveCount() == 0);

    // 읽지 못하면 제 머티리얼로 돌아가고 다시 하지 않는다.
    failsRead = true;
    CHECK(views.Update(world, target, MeshMaterialView::Masks, read));
    CHECK(VertexColorSlots(world, target.component) == 0 && reads == 3);
    CHECK(!views.Update(world, target, MeshMaterialView::Masks, read) && reads == 3);
    CHECK(views.Update(world, target, MeshMaterialView::None, read));

    // 두 번째 텍스처를 만들지 못하면 첫 번째도 남지 않는다.
    failsRead = false;
    scenes.terrain.limit = 1;
    CHECK(views.Update(world, target, MeshMaterialView::Masks, read));
    CHECK(VertexColorSlots(world, target.component) == 0 && scenes.materials.LiveCount() == 0);
    CHECK(views.Update(world, target, MeshMaterialView::None, read) && scenes.terrain.live == 0);
}

// 텍셀마다 B, G, R, A이고 홀수 폭의 남는 칸은 건너뛴다.
TEST(MeshMaterialViews_MaskImage) {
    SystemAllocator allocator;
    MaterialMaskData mask(allocator);
    mask.width = 3;
    mask.height = 2;
    // 빨강, 초록, 파랑 / 검정, 하양, 모르는 색.
    for (const uint8 cell : {uint8{0x10}, uint8{0xF2}, uint8{0x67}, uint8{0xFF}}) {
        REQUIRE(mask.cells.TryPushBack(cell));
    }

    Array<uint8> pixels(allocator);
    REQUIRE(editor::MakeMaterialMaskImage(mask, pixels));
    const uint8 expected[] = {0, 0, 255, 255, 0,   255, 0,   255, 255, 0,  0,  255,
                              0, 0, 0,   255, 255, 255, 255, 255, 13,  13, 13, 255};
    REQUIRE(pixels.Size() == sizeof(expected));
    for (usize index = 0; index < pixels.Size(); ++index) {
        CHECK(pixels[index] == expected[index]);
    }
}

// 머티리얼을 바꾸는 두 보기는 하나만 켜진다.
TEST(MeshMaterialViews_OnlyOneIsShown) {
    editor::StaticMeshViewState views;
    views.Toggle(StaticMeshView::VertexColors);
    views.Toggle(StaticMeshView::MaterialMasks);
    CHECK(views.IsShown(StaticMeshView::MaterialMasks) &&
          !views.IsShown(StaticMeshView::VertexColors));
    views.Toggle(StaticMeshView::VertexColors);
    CHECK(!views.IsShown(StaticMeshView::MaterialMasks) &&
          views.IsShown(StaticMeshView::VertexColors) && views.IsShown(StaticMeshView::Sockets));
    views.Toggle(StaticMeshView::VertexColors);
    CHECK(!views.IsShown(StaticMeshView::MaterialMasks) &&
          !views.IsShown(StaticMeshView::VertexColors));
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
