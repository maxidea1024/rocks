#include "SplineMeshBench.h"

#include <Renderer/VirtualTextureDamage.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 장면이 바뀔 때 다시 그릴 가상 텍스처의 범위를 모으는 시험이다(Docs/Design/VirtualTexture 8.3절).
using namespace rocks;
using namespace rocks::render;
using namespace rocks::renderer_test;

namespace virtual_texture_scene_damage_tests_file {

constexpr RenderSceneId DamageScene{9, 1, 0};
constexpr RenderVirtualTextureId PaintedTexture{AssetId{Guid{0x5344, 1}}};

// 렌더러처럼 적용 → 머티리얼 변화 → 주 pass 판정 → 범위 모으기 순으로 돈다. 메시는 한 변이 100
// cm다.
struct DamageBench {
    DamageBench() noexcept
        : meshes(allocator), materials(allocator), scene(allocator, DamageScene), mesh(50.0) {
        ready = materials.ready && meshes.Add(BoxMeshId(), mesh.desc).IsOk();
    }

    ~DamageBench() {
        scene.Clear(meshes, materials);
    }

    static RenderInstanceAdd Painted(RenderInstanceAdd add) noexcept {
        add.desc.virtualTexture.textures = Span<const RenderVirtualTextureId>(&PaintedTexture, 1);
        return add;
    }

    bool Step(const SceneChangeList& changes = SceneChangeList{}) noexcept {
        scene.PendingVirtualTextureDamage().Clear();
        ++frame;
        if (!scene.ApplyInstanceChanges(changes, meshes, materials, frame)) {
            return false;
        }

        scene.ApplyMaterialChanges(materials.table, true);
        materials.table.ClearChanged();
        scene.VirtualTextureVolumes().Choose(true);
        scene.UpdateVirtualTexturePrimitives(false, false);
        scene.CollectVirtualTextureDamage(materials.table);
        return true;
    }

    bool Add(const RenderInstanceAdd& add) noexcept {
        SceneChangeList changes;
        changes.adds = Span<const RenderInstanceAdd>(&add, 1);
        return Step(changes) && scene.IsAlive(add.id);
    }

    bool Move(uint32 row, double x) noexcept {
        RenderInstanceTransform update;
        update.id = InstanceId(row);
        update.localToWorld = TranslationOf(x);
        update.actorWorldPosition = Vec3d(x, 0.0, 0.0);
        SceneChangeList changes;
        changes.transforms = Span<const RenderInstanceTransform>(&update, 1);
        return Step(changes);
    }

    bool SetFlags(uint32 row, uint32 flags) noexcept {
        const RenderInstanceFlagsUpdate update{InstanceId(row), flags};
        SceneChangeList changes;
        changes.flagUpdates = Span<const RenderInstanceFlagsUpdate>(&update, 1);
        return Step(changes);
    }

    bool UpdateGroup(const RenderInstanceGroupUpdate& update) noexcept {
        SceneChangeList changes;
        changes.instanceGroupUpdates = Span<const RenderInstanceGroupUpdate>(&update, 1);
        return Step(changes);
    }

    Span<const Box<double>> Boxes(bool high = false) noexcept {
        const Span<const VirtualTextureDamage::Texture> textures =
            scene.PendingVirtualTextureDamage().Textures();
        return textures.IsEmpty() ? Span<const Box<double>>() : textures[0].Boxes(high);
    }

    // 다시 그릴 것이 X가 [low, high]인 상자 하나인가다.
    bool IsOne(double low, double high) noexcept {
        const Span<const Box<double>> boxes = Boxes();
        return boxes.Size() == 1 && Matches(boxes[0], low, high);
    }

    static bool Matches(const Box<double>& box, double low, double high) noexcept {
        return math::Abs(box.min.x - low) < 0.01 && math::Abs(box.max.x - high) < 0.01;
    }

    SystemAllocator allocator;
    RenderMeshTable meshes;
    ReadyMaterials materials;
    RenderScene scene;
    BoxMesh mesh;
    uint64 frame = 0;
    bool ready = false;
};

} // namespace virtual_texture_scene_damage_tests_file

using namespace virtual_texture_scene_damage_tests_file;

TEST(VirtualTextureSceneDamage_FollowsAddMoveAndRemove) {
    DamageBench bench;
    REQUIRE(bench.ready);
    // 가상 텍스처에 그리지 않는 물체는 아무 범위도 만들지 않는다.
    REQUIRE(bench.Add(InstanceAddOf(5, TranslationOf(0.0))));
    CHECK(bench.scene.PendingVirtualTextureDamage().IsEmpty());

    REQUIRE(bench.Add(DamageBench::Painted(InstanceAddOf(0, TranslationOf(1000.0)))));
    CHECK(bench.IsOne(950.0, 1050.0));
    REQUIRE(bench.Step());
    CHECK(bench.Boxes().IsEmpty());

    // 옮기면 옛 자리와 새 자리다. 다음 프레임의 velocity 맞춤은 그림이 같다.
    REQUIRE(bench.Move(0, 3000.0));
    REQUIRE(bench.Boxes().Size() == 2);
    CHECK(DamageBench::Matches(bench.Boxes()[0], 950.0, 1050.0));
    CHECK(DamageBench::Matches(bench.Boxes()[1], 2950.0, 3050.0));
    REQUIRE(bench.Step());
    CHECK(bench.Boxes().IsEmpty());
    REQUIRE(bench.Move(0, 3000.0));
    CHECK(bench.Boxes().IsEmpty());

    const RenderInstanceId id = InstanceId(0);
    SceneChangeList removal;
    removal.removes = Span<const RenderInstanceId>(&id, 1);
    REQUIRE(bench.Step(removal));
    CHECK(bench.IsOne(2950.0, 3050.0));
}

// 값을 바꾸면 같은 packet에서 지우고 다시 더한다. 옛 그림과 새 그림을 모두 다시 그린다.
TEST(VirtualTextureSceneDamage_ReplacedRowsRedrawBoth) {
    DamageBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(DamageBench::Painted(InstanceAddOf(0, TranslationOf(0.0)))));
    const RenderInstanceId old = InstanceId(0);
    RenderInstanceAdd add = DamageBench::Painted(InstanceAddOf(0, TranslationOf(500.0)));
    add.id = InstanceId(0, 2);
    SceneChangeList changes;
    changes.removes = Span<const RenderInstanceId>(&old, 1);
    changes.adds = Span<const RenderInstanceAdd>(&add, 1);
    REQUIRE(bench.Step(changes));
    REQUIRE(bench.Boxes().Size() == 2);
    CHECK(DamageBench::Matches(bench.Boxes()[0], -50.0, 50.0));
    CHECK(DamageBench::Matches(bench.Boxes()[1], 450.0, 550.0));
}

// 숨기고 보이는 것은 제거와 추가다. 선택은 그림을 바꾸지 않고, 고른 물체를 옮기면 먼저 그린다.
TEST(VirtualTextureSceneDamage_FollowsGameVisibilityAndSelection) {
    DamageBench bench;
    REQUIRE(bench.ready);
    RenderInstanceAdd add = DamageBench::Painted(InstanceAddOf(0, TranslationOf(0.0)));
    // 주 pass에서는 늘 빼지만 가상 텍스처에는 그린다.
    add.desc.virtualTexture.mainPass = RenderVirtualTextureMainPass::Never;
    REQUIRE(bench.Add(add));
    CHECK(bench.scene.Flags(0) == 0 && bench.IsOne(-50.0, 50.0));

    REQUIRE(bench.SetFlags(0, PlainInstanceFlags | RenderInstanceEditorSelected));
    CHECK(bench.scene.PendingVirtualTextureDamage().IsEmpty());
    REQUIRE(bench.Move(0, 500.0));
    CHECK(bench.Boxes(true).Size() == 2 && bench.Boxes(false).IsEmpty());
    REQUIRE(bench.SetFlags(0, PlainInstanceFlags));
    CHECK(bench.scene.PendingVirtualTextureDamage().IsEmpty());

    REQUIRE(bench.SetFlags(0, 0));
    CHECK(bench.IsOne(450.0, 550.0));
    // 숨은 동안의 이동은 다시 그릴 것이 없다. 보이면 새 자리만 그린다.
    REQUIRE(bench.Move(0, 900.0));
    CHECK(bench.Boxes().IsEmpty());
    REQUIRE(bench.SetFlags(0, PlainInstanceFlags));
    CHECK(bench.IsOne(850.0, 950.0));
}

// 그릴 수 없는 종류(입자)는 목록이 있어도 범위를 만들지 않는다.
TEST(VirtualTextureSceneDamage_IgnoresKindsThatCannotDraw) {
    DamageBench bench;
    REQUIRE(bench.ready);
    RenderInstanceAdd add = DamageBench::Painted(InstanceAddOf(0, TranslationOf(0.0)));
    add.desc.kind = RenderInstanceKind::Particles;
    add.desc.mesh = RenderMeshId{};
    add.desc.sectionMaterials = {};
    add.desc.localBounds.extent = Vec3d(50.0, 50.0, 50.0);
    add.desc.localBounds.sphereRadius = 86.6;
    REQUIRE(bench.Add(add));
    REQUIRE(bench.Move(0, 100.0));
    CHECK(bench.scene.PendingVirtualTextureDamage().IsEmpty());
}

// 새 판의 머티리얼, 다른 머티리얼, 섹션 숨기기는 다시 그린다. 파라미터만 바뀐 갱신은 아니다.
TEST(VirtualTextureSceneDamage_FollowsMaterialsAndSections) {
    DamageBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(DamageBench::Painted(InstanceAddOf(0, TranslationOf(0.0)))));
    REQUIRE(bench.materials.table.Replace(DrawMaterialId, bench.materials.material.Desc()));
    REQUIRE(bench.Step());
    CHECK(bench.Boxes().Size() == 1);

    // 다른 머티리얼을 배정한다.
    TestMaterialOptions options;
    options.usesParameter = true;
    // 자르는 머티리얼이라야 값만 바뀌어도 바뀐 목록에 든다.
    options.blendMode = BlendMode::Masked;
    options.usesOpacityMask = true;
    TestMaterial tinted(bench.allocator, options);
    constexpr RenderMaterialId TintedId{SlotHandle{1, 1}};
    REQUIRE(tinted.ready && bench.materials.table.Add(TintedId, tinted.Desc()));
    REQUIRE(bench.Step());
    CHECK(bench.Boxes().IsEmpty());
    const RenderMaterialAssignment assignment{InstanceId(0), 0, TintedId};
    SceneChangeList assigned;
    assigned.materialAssignments = Span<const RenderMaterialAssignment>(&assignment, 1);
    REQUIRE(bench.Step(assigned));
    CHECK(bench.Boxes().Size() == 1);

    // 파라미터 값만 바뀌었다.
    tinted.parameters[0].defaults[0] = 0.9f;
    RenderMaterialUpdate tint;
    tint.id = TintedId;
    tint.parameters = tinted.parameters.View();
    REQUIRE(bench.materials.table.Update(tint));
    CHECK(!bench.materials.table.Changed().IsEmpty());
    REQUIRE(bench.Step());
    CHECK(bench.Boxes().IsEmpty());

    const uint8 hidden = RenderSectionHidden;
    RenderInstanceSectionStates states;
    states.id = InstanceId(0);
    states.states = Span<const uint8>(&hidden, 1);
    SceneChangeList changes;
    changes.sectionStateUpdates = Span<const RenderInstanceSectionStates>(&states, 1);
    REQUIRE(bench.Step(changes));
    CHECK(bench.Boxes().Size() == 1);
    REQUIRE(bench.Step(changes));
    CHECK(bench.Boxes().IsEmpty());
}

// 섹션의 선택 표시는 윤곽선만 바꾼다.
TEST(VirtualTextureSceneDamage_IgnoresSectionOutlines) {
    DamageBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(DamageBench::Painted(InstanceAddOf(0, TranslationOf(0.0)))));
    const uint8 notOutlined = RenderSectionNotOutlined;
    RenderInstanceSectionStates states;
    states.id = InstanceId(0);
    states.states = Span<const uint8>(&notOutlined, 1);
    SceneChangeList changes;
    changes.sectionStateUpdates = Span<const RenderInstanceSectionStates>(&states, 1);
    REQUIRE(bench.Step(changes));
    CHECK(bench.scene.PendingVirtualTextureDamage().IsEmpty());
}

// 자리는 그대로이고 Actor의 위치만 바뀌어도 머티리얼이 읽을 수 있어 다시 그린다.
TEST(VirtualTextureSceneDamage_FollowsTheActorPosition) {
    DamageBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(DamageBench::Painted(InstanceAddOf(0, TranslationOf(0.0)))));
    REQUIRE(bench.Move(0, 0.0));
    CHECK(bench.Boxes().IsEmpty());
    RenderInstanceTransform update;
    update.id = InstanceId(0);
    update.localToWorld = TranslationOf(0.0);
    update.actorWorldPosition = Vec3d(0.0, 70.0, 0.0);
    SceneChangeList changes;
    changes.transforms = Span<const RenderInstanceTransform>(&update, 1);
    REQUIRE(bench.Step(changes));
    CHECK(bench.IsOne(-50.0, 50.0));
}

// 머티리얼은 장면들이 함께 쓴다. 다른 장면을 적용하는 프레임에 바뀐 것도 이 장면의 다음 적용이
// 모은다.
TEST(VirtualTextureSceneDamage_RemembersMaterialsChangedByAnotherScene) {
    DamageBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(DamageBench::Painted(InstanceAddOf(0, TranslationOf(0.0)))));
    REQUIRE(bench.Step());
    CHECK(bench.Boxes().IsEmpty());
    REQUIRE(bench.materials.table.Replace(DrawMaterialId, bench.materials.material.Desc()));
    bench.scene.ApplyMaterialChanges(bench.materials.table, false);
    bench.materials.table.ClearChanged();
    CHECK(bench.Boxes().IsEmpty());
    REQUIRE(bench.Step());
    CHECK(bench.IsOne(-50.0, 50.0));
}

TEST(VirtualTextureSceneDamage_FollowsSplineShapes) {
    DamageBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(DamageBench::Painted(SplineAddOf(0, Mat4d::Identity(), BentSpline(400.0f)))));
    CHECK(bench.IsOne(0.0, 400.0));
    const RenderSplineMeshUpdate update = SplineUpdateOf(0, BentSpline(600.0f));
    SceneChangeList changes;
    changes.splineMeshUpdates = Span<const RenderSplineMeshUpdate>(&update, 1);
    REQUIRE(bench.Step(changes));
    // 새 상자가 옛 상자를 덮는다.
    CHECK(bench.IsOne(0.0, 600.0));
    REQUIRE(bench.Step());
    CHECK(bench.Boxes().IsEmpty());
}

// 묶음은 바뀐 자리의 옛 상자와 새 상자만 다시 그린다. 묶음을 옮기거나 모든 자리를 바꾸면 전체다.
TEST(VirtualTextureSceneDamage_RedrawsOnlyTheChangedSlots) {
    DamageBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(DamageBench::Painted(GroupAddOf(0, Mat4d::Identity()))));
    // 인스턴스가 없는 묶음은 그릴 것이 없다.
    CHECK(bench.Boxes().IsEmpty());
    REQUIRE(bench.UpdateGroup(
        AllSlots(InstanceId(0), GroupValues(8), MakeLinePayload(bench.allocator, 8, 1000.0))));
    CHECK(bench.IsOne(-50.0, 7050.0));

    GroupUpdate moved(bench.allocator, InstanceId(0), GroupValues(8));
    moved.Place(2, GroupLocalAt(2500.0, 0.0, 0.0));
    REQUIRE(bench.UpdateGroup(moved.View()));
    REQUIRE(bench.Boxes().Size() == 2);
    CHECK(DamageBench::Matches(bench.Boxes()[0], 1950.0, 2050.0));
    CHECK(DamageBench::Matches(bench.Boxes()[1], 2450.0, 2550.0));
    // 움직임이 끝난 다음 프레임은 그림이 같다.
    REQUIRE(bench.Step());
    CHECK(bench.Boxes().IsEmpty());

    GroupUpdate emptied(bench.allocator, InstanceId(0), GroupValues(8));
    GroupUpdate::Push(emptied.emptied, 7u);
    REQUIRE(bench.UpdateGroup(emptied.View()));
    CHECK(bench.IsOne(6950.0, 7050.0));

    // 끝 자리가 빠진 뒤의 상자를 기억한다.
    REQUIRE(bench.Move(0, 10000.0));
    REQUIRE(bench.Boxes().Size() == 2);
    CHECK(DamageBench::Matches(bench.Boxes()[0], -50.0, 6050.0));
    CHECK(DamageBench::Matches(bench.Boxes()[1], 9950.0, 16050.0));
}

// 자리의 custom data도 그림이다. 바뀐 자리가 너무 많으면 하나씩 보지 않고 묶음 전체다.
TEST(VirtualTextureSceneDamage_FollowsSlotDataAndLargeUpdates) {
    DamageBench bench;
    REQUIRE(bench.ready);
    constexpr uint32 SlotCount = 1100;
    REQUIRE(bench.Add(DamageBench::Painted(GroupAddOf(0, Mat4d::Identity()))));
    REQUIRE(bench.UpdateGroup(AllSlots(InstanceId(0), GroupValues(SlotCount, 2),
                                       MakeLinePayload(bench.allocator, SlotCount, 1000.0, 2))));
    GroupUpdate custom(bench.allocator, InstanceId(0), GroupValues(SlotCount, 2));
    const float values[] = {0.5f, 0.25f};
    custom.Custom(3, values);
    REQUIRE(bench.UpdateGroup(custom.View()));
    CHECK(bench.IsOne(2950.0, 3050.0));

    GroupUpdate many(bench.allocator, InstanceId(0), GroupValues(SlotCount, 2));
    for (uint32 slot = 0; slot < 1025; ++slot) {
        many.Place(slot, GroupLocalAt(1000.0 * slot, 0.0, 0.0));
    }

    REQUIRE(bench.UpdateGroup(many.View()));
    CHECK(bench.IsOne(-50.0, 1000.0 * (SlotCount - 1) + 50.0));
}
