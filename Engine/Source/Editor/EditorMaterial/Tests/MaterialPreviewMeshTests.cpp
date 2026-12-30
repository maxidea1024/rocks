#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Preview/MaterialPreviewChoice.h"
#include "../Private/Preview/MaterialPreviewSlots.h"
#include "MaterialPreviewTestSupport.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/ProjectLayout.h>
#include <Base/Compiler.h>
#include <Core/Build/BuildInfo.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <Material/EngineMaterialIds.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Platform/File.h>
#include <Projects/EngineDirectory.h>
#include <TestSupport/Test.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <World/World.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/MeshComponent.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshLoadInfo.h>

// 머티리얼 미리보기가 쓰는 메시의 시험이다(Docs/Design/MaterialEditor 12.6절 ME6b): 도형의 에셋이
// 엔진 콘텐츠에 있음, 메시 끌어 놓기, 정적 메시와 스킨 메시 사이 바꾸기, 로드한 메시의 슬롯 켜고
// 끄기와 메뉴, 두 창이 나누는 슬롯 기억, 메시 에셋의 슬롯 읽기.
#if ROCKS_WITH_EDITOR_DATA

namespace material_preview_mesh_tests_file {

using namespace rocks;
using namespace rocks::material_preview_test;
using editor::AssetDragItem;
using editor::AssetDragOperation;
using editor::MaterialPreviewShape;
using editor::MaterialPreviewShapeInfo;
using editor::MaterialPreviewSlot;
using editor_session_test::SessionScene;

namespace {

constexpr uint64 SlotStaticMeshId = 4201;
constexpr uint64 SlotSkeletalMeshId = 4202;
constexpr uint64 SlotOriginalMaterialId = 4203;
constexpr uint64 LateSkeletalMeshId = 4204;
constexpr usize EngineRootBytes = 1024;
constexpr StringView EngineContentMount = "/Engine/";

// 지금 정적 메시를 슬롯이 slots개인 메시로 로드한 것처럼 만들고 한 프레임을 돌린다.
bool GiveSlots(MaterialBench& bench, uint32 slots) noexcept {
    StaticMeshLoadInfo info(bench.env.allocator);
    info.materialSlotCount = slots;
    const auto given = bench.preview->Scene()->GetWorld().With<StaticMeshComponent>(
        bench.preview->MeshComponent(), [&info](StaticMeshComponent& component) noexcept {
            return component.ApplyLoadedMeshInfo(component.GetStaticMesh().asset, info);
        });
    bench.SceneFrame();
    return given.IsOk() && bench.preview->SlotCount() == slots;
}

// 편집 중인 머티리얼을 덮어쓴 슬롯의 비트 묶음이다(스킨 메시도 된다).
uint64 ShownSlots(MaterialBench& bench) noexcept {
    uint64 shown = 0;
    (void)bench.preview->Scene()->GetWorld().With<rocks::MeshComponent>(
        bench.preview->MeshComponent(), [&shown](rocks::MeshComponent& component) noexcept {
            for (uint32 slot = 0; slot < 64; ++slot) {
                const auto* material = component.OverrideMaterial(slot);
                if (material != nullptr && material->asset == FixedId(PreviewMaterialId)) {
                    shown |= uint64{1} << slot;
                }
            }
        });
    return shown;
}

// element 아래의 체크 상자를 순서대로 모은다.
usize CollectCheckBoxes(ui::Element& element, Span<ui::CheckBox*> out, usize count = 0) noexcept {
    if (auto* box = ui::ElementCast<ui::CheckBox>(&element)) {
        if (count < out.Size()) {
            out[count] = box;
        }

        return count + 1;
    }

    for (usize index = 0; index < element.ChildCount(); ++index) {
        if (ui::Element* child = element.ChildAt(index)) {
            count = CollectCheckBoxes(*child, out, count);
        }
    }

    return count;
}

// 정적 메시, 스킨 메시, 머티리얼 하나씩이 색인에 있는 에셋 세션이다.
struct MeshAssets {
    explicit MeshAssets(AssetEnv& env, const char* project, const char* engine) noexcept
        : scene(env, project, engine) {
        ready = scene.Prepare(env, nullptr) && scene.Open(env) &&
                Create("/Game/SM_Preview", GeneratedType<StaticMesh>::Id(), SlotStaticMeshId) &&
                Create("/Game/SK_Preview", GeneratedType<SkeletalMesh>::Id(), SlotSkeletalMeshId) &&
                Create("/Game/M_Original", GeneratedType<Material>::Id(), SlotOriginalMaterialId);
    }

    bool Create(StringView text, TypeId type, uint64 id) noexcept {
        auto path = ParseLogicalPath(scene.allocator, text);
        auto scope = scene.session.BeginWrite();
        return path && scope && scene.session.Packages().Create(path.Value(), type, FixedId(id)) &&
               scene.session.Packages().Save(FixedId(id), scope.Value().Lock(), {});
    }

    ObjectRegistry& Registry() noexcept {
        return scene.session.Packages().Registry();
    }

    ObjectHandle Object(uint64 id) noexcept {
        return RepresentativeOf(scene.session.Packages(), id);
    }

    // T(id)에 이름 있는 슬롯(머티리얼이 있다)과 이름 없는 슬롯(비었다)을 더한다.
    template <class T>
    bool AddSlots(uint64 id) noexcept {
        ObjectRegistry& registry = Registry();
        const ObjectHandle mesh = Object(id);
        const ObjectHandle material = Object(SlotOriginalMaterialId);
        auto name = registry.Names()->TryIntern("Body");
        return name && WithBorrow<T>(registry, mesh, [&](T& value) noexcept {
                   auto named =
                       registry.AddElement(registry.OwnerAccess(), mesh, value.materialSlots);
                   if (!named) {
                       return false;
                   }

                   MeshMaterialSlot& slot = value.materialSlots[named.Value()];
                   slot.slotName = name.Value();
                   return registry
                              .SetElementReference(registry.OwnerAccess(), mesh,
                                                   value.materialSlots, named.Value(),
                                                   slot.material, material)
                              .IsOk() &&
                          registry.AddElement(registry.OwnerAccess(), mesh, value.materialSlots)
                              .IsOk();
               });
    }

    SessionScene scene;
    bool ready = false;
};

} // namespace

// 도형 표의 에셋은 모두 엔진 콘텐츠에 있는 정적 메시다. 없으면 고른 도형이 보이지 않는다.
TEST(MaterialPreview_ShapeAssetsExist) {
    SystemAllocator allocator;
    char engine[EngineRootBytes] = {};
    auto found = FindEngineDirectory(Span<char>(engine));
    REQUIRE(found);
    const StringView engineRoot(engine, found.Value());
    ProjectLayout layout(allocator);
    REQUIRE(layout.Initialize(engineRoot, engineRoot));
    AssetIndex index(allocator, layout);
    PackageReadOptions options;
    options.expectedKind = PackageKind::Editor;
    options.engineVersion = build::CurrentEngineVersion();
    usize shapes = 0;
    for (const MaterialPreviewShapeInfo& shape : editor::MaterialPreviewShapes()) {
        if (shape.path.IsEmpty()) {
            CHECK(shape.shape == MaterialPreviewShape::Mesh);
            continue;
        }

        const usize mount = EngineContentMount.ByteCount();
        StringBuilder<> file(allocator);
        REQUIRE(file.TryAppendFormat("{}.rasset",
                                     shape.path.SliceBytes(mount, shape.path.ByteCount() - mount)));
        REQUIRE(index.Refresh(platform::PhysicalFileSystem(), AssetMount::Engine, file.View(),
                              options));
        auto path = ParseLogicalPath(allocator, shape.path);
        REQUIRE(path);
        auto entry = index.FindByPath(path.Value());
        REQUIRE(entry);
        CHECK(entry.Value()->type == GeneratedType<StaticMesh>::Id());
        ++shapes;
    }

    CHECK(shapes == 5);
}

// 정적 메시와 스킨 메시를 끌어 놓으면 그 메시에 보이고 설정에도 남는다. 다른 에셋은 받지 않고,
// 미리보기를 놓은 뒤에는 아무것도 받지 않는다.
TEST(MaterialPreview_DropsMesh) {
    MaterialBench bench;
    REQUIRE(bench.ok && bench.preview->Build(bench.Args(), bench.preferences));
    editor::EditorPreviewViewport& viewport = *bench.preview->Viewport();
    Allocator& allocator = bench.env.allocator;
    const auto drag = [&](TypeId type, AssetId asset) noexcept {
        const AssetDragItem items[] = {{.path = "/Game/Dragged", .asset = asset, .type = type}};
        auto made = SharedPtr<AssetDragOperation>::TryMake(allocator, allocator, bench.shaper);
        CHECK(made && made.Value()->Initialize(items, Text::FromValue("Dragged")));
        return ui::DragEvent{.pointer = {},
                             .modifiers = {},
                             .operation = made ? made.Value() : SharedPtr<AssetDragOperation>()};
    };

    ui::DragEvent event = drag(GeneratedType<StaticMesh>::Id(), PreviewMeshA);
    CHECK(viewport.OnDragOver(event) == ui::DragOverReply::Accept);
    CHECK(viewport.OnDrop(event));
    CHECK(bench.Mesh() == PreviewMeshA && bench.SlotMaterial() == FixedId(PreviewMaterialId));
    CHECK(bench.preview->Choice().shape == MaterialPreviewShape::Mesh);
    CHECK(bench.preferences.Values().previewMesh == PreviewMeshA);

    event = drag(GeneratedType<Material>::Id(), PreviewMeshB);
    CHECK(viewport.OnDragOver(event) == ui::DragOverReply::Reject);
    CHECK(!viewport.OnDrop(event));
    CHECK(bench.Mesh() == PreviewMeshA);
    event = drag(GeneratedType<SkeletalMesh>::Id(), PreviewMeshB);
    CHECK(viewport.OnDragOver(event) == ui::DragOverReply::Accept);

    bench.preview->Release();
    CHECK(viewport.OnDragOver(event) == ui::DragOverReply::Unhandled);
    CHECK(!viewport.OnDrop(event));
    CHECK(bench.preferences.Values().previewMesh == PreviewMeshA);
}

// 색인에서 스킨 메시로 아는 에셋은 스킨 메시 컴포넌트로 보이고 정적 메시로 돌아온다. 어느 쪽이든
// 고른 슬롯에 머티리얼이 다시 들어가고, 앞의 액터는 바로 사라진다.
TEST(MaterialPreview_SwitchesMeshKind) {
    MaterialBench bench;
    REQUIRE(bench.ok);
    MeshAssets assets(bench.env, "material-mesh-project", "material-mesh-engine");
    REQUIRE(assets.ready);
    AssetEditorArgs args = bench.Args();
    args.details.assets = &assets.scene.session;
    REQUIRE(bench.preview->Build(args, bench.preferences));
    World& world = bench.preview->Scene()->GetWorld();
    const auto actors = [&world]() noexcept {
        usize count = 0;
        world.ForEachActor([&count](ObjectHandle) noexcept { ++count; });
        return count;
    };
    const usize before = actors();

    bench.preview->Choose(
        {.shape = MaterialPreviewShape::Mesh, .mesh = FixedId(SlotSkeletalMeshId)});
    const auto skinned = world.With<SkeletalMeshComponent>(
        bench.preview->MeshComponent(), [](SkeletalMeshComponent& component) noexcept {
            return component.GetSkinnedAsset().asset;
        });
    REQUIRE(skinned);
    CHECK(skinned.Value() == FixedId(SlotSkeletalMeshId));
    CHECK(ShownSlots(bench) == 1 && actors() == before);

    bench.preview->Choose({.shape = MaterialPreviewShape::Mesh, .mesh = FixedId(SlotStaticMeshId)});
    CHECK(bench.Mesh() == FixedId(SlotStaticMeshId));
    CHECK(ShownSlots(bench) == 1 && actors() == before);

    // 고른 뒤에야 색인된 스킨 메시도 제 종류로 바뀐다.
    const AssetId late = FixedId(LateSkeletalMeshId);
    bench.preview->Choose({.shape = MaterialPreviewShape::Mesh, .mesh = late});
    CHECK(bench.Mesh() == late);
    REQUIRE(assets.Create("/Game/SK_Late", GeneratedType<SkeletalMesh>::Id(), LateSkeletalMeshId));
    bench.SceneFrame();
    const auto found = world.With<SkeletalMeshComponent>(
        bench.preview->MeshComponent(), [](SkeletalMeshComponent& component) noexcept {
            return component.GetSkinnedAsset().asset;
        });
    REQUIRE(found);
    CHECK(found.Value() == late && actors() == before);
    // World는 에셋 세션보다 먼저 사라진다.
    bench.preview->Release();
}

// custom primitive data는 도형과 메시의 종류를 바꿔도 남는다. 짧은 목록은 앞의 긴 값을 남기지
// 않는다.
TEST(MaterialPreview_CustomPrimitiveData) {
    MaterialBench bench;
    REQUIRE(bench.ok);
    MeshAssets assets(bench.env, "material-data-project", "material-data-engine");
    REQUIRE(assets.ready);
    AssetEditorArgs args = bench.Args();
    args.details.assets = &assets.scene.session;
    REQUIRE(bench.preview->Build(args, bench.preferences));
    World& world = bench.preview->Scene()->GetWorld();
    const auto holds = [&](Span<const float> expected) noexcept {
        const auto same = world.With<MeshComponent>(
            bench.preview->MeshComponent(), [&](MeshComponent& component) noexcept {
                const Span<const float> data = component.CustomPrimitiveData();
                bool isSame = data.Size() == expected.Size();
                for (usize index = 0; isSame && index < data.Size(); ++index) {
                    isSame = data[index] == expected[index];
                }

                return isSame && component.DefaultCustomPrimitiveData().IsEmpty();
            });
        return same && same.Value();
    };
    const float values[] = {0.5f, 0.0f, 2.0f};
    bench.preview->SetCustomPrimitiveData(values);
    CHECK(holds(values));
    bench.preview->Choose(
        {.shape = MaterialPreviewShape::Mesh, .mesh = FixedId(SlotSkeletalMeshId)});
    CHECK(holds(values));
    bench.preview->SetCustomPrimitiveData(Span<const float>(values, 1));
    CHECK(holds(Span<const float>(values, 1)));
    bench.preview->Choose({.shape = MaterialPreviewShape::Sphere});
    CHECK(holds(Span<const float>(values, 1)));
    bench.preview->SetCustomPrimitiveData({});
    CHECK(holds({}));
    // World는 에셋 세션보다 먼저 사라진다.
    bench.preview->Release();
}

// 로드한 메시의 슬롯마다 고른 대로 넣는다. 슬롯이 는 새 판이 오면 는 슬롯도 채우고, 모두 켜고
// 끄기는 메시에 있는 슬롯만 바꾼다.
TEST(MaterialPreview_LoadedMeshSlots) {
    MaterialBench bench;
    REQUIRE(bench.ok && bench.WriteMesh(PreviewMeshA));
    REQUIRE(bench.preferences.SetPreviewSlots(0b10101));
    REQUIRE(bench.preview->Build(bench.Args(), bench.preferences));
    CHECK(ShownSlots(bench) == 0b1);
    REQUIRE(GiveSlots(bench, 3));
    CHECK(ShownSlots(bench) == 0b101);

    bench.preview->ShowAllSlots(true);
    CHECK(ShownSlots(bench) == 0b111);
    CHECK(bench.preferences.Values().previewSlots == 0b10111);
    bench.preview->ShowSlot(1, false);
    CHECK(ShownSlots(bench) == 0b101);
    bench.preview->ShowAllSlots(false);
    CHECK(ShownSlots(bench) == 0);
    CHECK(bench.preferences.Values().previewSlots == 0b10000);

    REQUIRE(GiveSlots(bench, 5));
    CHECK(ShownSlots(bench) == 0b10000);
}

// 두 창이 저마다 고친 슬롯은 합쳐서 기억한다. 열린 창의 모습은 서로 바꾸지 않는다.
TEST(MaterialPreview_SlotMemoryMerges) {
    MaterialBench bench;
    REQUIRE(bench.ok && bench.WriteMesh(PreviewMeshA));
    REQUIRE(bench.preview->Build(bench.Args(false), bench.preferences));
    auto made = SharedPtr<MaterialPreview>::TryMake(bench.env.allocator, bench.env.allocator);
    REQUIRE(made);
    MaterialPreview& other = *made.Value();
    REQUIRE(other.Build(bench.Args(false), bench.preferences));

    bench.preview->ShowSlot(1, true);
    other.ShowSlot(2, true);
    CHECK(bench.preferences.Values().previewSlots == 0b111);
    CHECK(!bench.preview->IsSlotShown(2) && !other.IsSlotShown(1));
    other.ShowSlot(0, false);
    CHECK(bench.preferences.Values().previewSlots == 0b110);
    CHECK(bench.preview->IsSlotShown(0));
    other.Release();
}

// 슬롯 메뉴는 모두 켜기, 모두 끄기, 슬롯마다 체크 상자다. 체크는 지금 값을 따르고, 고른 뒤에도
// 메뉴가 열려 있다.
TEST(MaterialPreview_SlotMenu) {
    MaterialBench bench;
    REQUIRE(bench.ok && bench.WriteMesh(PreviewMeshA));
    REQUIRE(bench.preview->Build(bench.Args(), bench.preferences));
    REQUIRE(GiveSlots(bench, 2));
    Array<MaterialPreviewSlot> slots(bench.env.allocator);
    MaterialPreviewSlot body(bench.env.allocator);
    REQUIRE(body.name.TryAssign("Body"));
    REQUIRE(slots.TryPushBack(Move(body)));
    REQUIRE(slots.TryPushBack(MaterialPreviewSlot(bench.env.allocator)));
    const SharedPtr<ui::MenuPanel> panel = bench.MakePanel([&](ui::MenuBuilder& menu) noexcept {
        return editor::FillMaterialPreviewSlotMenu(menu, bench.env.allocator, bench.preview,
                                                   slots.View());
    });
    REQUIRE(panel);
    ui::MenuRow* rows[4] = {};
    REQUIRE(CollectRows(*panel, rows) >= 2);
    ui::CheckBox* boxes[4] = {};
    REQUIRE(CollectCheckBoxes(*panel, boxes) == 2);
    // 묶은 상태는 프레임의 속성 갱신이 읽는다.
    panel->UpdateBoundAttributes();
    CHECK(boxes[0]->GetState() == ui::CheckState::Checked);
    CHECK(boxes[1]->GetState() == ui::CheckState::Unchecked);

    rows[0]->Invoke();
    panel->UpdateBoundAttributes();
    CHECK(ShownSlots(bench) == 0b11 && boxes[1]->GetState() == ui::CheckState::Checked);
    rows[1]->Invoke();
    panel->UpdateBoundAttributes();
    CHECK(ShownSlots(bench) == 0 && boxes[0]->GetState() == ui::CheckState::Unchecked);
}

// 정적 메시와 스킨 메시의 슬롯을 순서대로 읽는다. 머티리얼을 정하지 않은 슬롯은 엔진 기본
// 머티리얼이다.
TEST(MaterialPreview_ReadsMeshSlots) {
    MaterialBench bench;
    REQUIRE(bench.ok);
    MeshAssets assets(bench.env, "material-slot-project", "material-slot-engine");
    REQUIRE(assets.ready);
    REQUIRE(assets.AddSlots<StaticMesh>(SlotStaticMeshId));
    REQUIRE(assets.AddSlots<SkeletalMesh>(SlotSkeletalMeshId));
    Array<MaterialPreviewSlot> slots(bench.env.allocator);
    REQUIRE(
        editor::ReadMeshMaterialSlots(assets.Registry(), assets.Object(SlotStaticMeshId), slots));
    REQUIRE(slots.Size() == 2);
    REQUIRE(
        editor::ReadMeshMaterialSlots(assets.Registry(), assets.Object(SlotSkeletalMeshId), slots));
    REQUIRE(slots.Size() == 4);
    for (usize mesh = 0; mesh < 2; ++mesh) {
        const MaterialPreviewSlot& named = slots[mesh * 2];
        const MaterialPreviewSlot& empty = slots[mesh * 2 + 1];
        CHECK(named.name.View() == "Body" && named.material == FixedId(SlotOriginalMaterialId));
        CHECK(empty.name.IsEmpty() && empty.material == EngineDefaultSurfaceMaterialId);
    }

    CHECK(editor::ReadMeshMaterialSlots(assets.Registry(), assets.Object(SlotOriginalMaterialId),
                                        slots)
              .Error() == ErrorCode::TypeMismatch);
    CHECK(slots.Size() == 4);
}

} // namespace material_preview_mesh_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
