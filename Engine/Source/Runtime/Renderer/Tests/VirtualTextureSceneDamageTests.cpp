#include "SplineMeshBench.h"

#include <Base/InitializerList.h>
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

    // row를 빼고 같은 packet에서 add를 더하며 lods를 준다.
    bool Replace(uint32 row, uint32 generation, const RenderInstanceAdd& add,
                 Span<const RenderVirtualTextureLod> lods) noexcept {
        const RenderInstanceId old = InstanceId(row, generation);
        const RenderVirtualTextureLods list{add.id, lods};
        SceneChangeList changes;
        changes.removes = Span<const RenderInstanceId>(&old, 1);
        changes.adds = Span<const RenderInstanceAdd>(&add, 1);
        changes.virtualTextureLods =
            Span<const RenderVirtualTextureLods>(&list, lods.IsEmpty() ? 0 : 1);
        return Step(changes) && scene.IsAlive(add.id);
    }

    bool SendLods(RenderInstanceId id, Span<const RenderVirtualTextureLod> lods) noexcept {
        const RenderVirtualTextureLods list{id, lods};
        SceneChangeList changes;
        changes.virtualTextureLods = Span<const RenderVirtualTextureLods>(&list, 1);
        return Step(changes);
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

    Span<const VirtualTextureDamage::Area> Boxes(bool high = false) noexcept {
        const Span<const VirtualTextureDamage::Texture> textures =
            scene.PendingVirtualTextureDamage().Textures();
        return textures.IsEmpty() ? Span<const VirtualTextureDamage::Area>()
                                  : textures[0].Areas(high);
    }

    // 다시 그릴 것이 X가 [low, high]인 상자 하나인가다.
    bool IsOne(double low, double high) noexcept {
        const Span<const VirtualTextureDamage::Area> boxes = Boxes();
        return boxes.Size() == 1 && Matches(boxes[0], low, high);
    }

    static bool Matches(const VirtualTextureDamage::Area& area, double low, double high) noexcept {
        return math::Abs(area.box.min.x - low) < 0.01 && math::Abs(area.box.max.x - high) < 0.01;
    }

    SystemAllocator allocator;
    RenderMeshTable meshes;
    ReadyMaterials materials;
    RenderScene scene;
    BoxMesh mesh;
    uint64 frame = 0;
    bool ready = false;
};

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
    // 뺀 그림은 돌아오는지 본 뒤에 더하므로 새 그림보다 뒤다.
    REQUIRE(bench.Boxes().Size() == 2);
    CHECK(DamageBench::Matches(bench.Boxes()[0], 450.0, 550.0));
    CHECK(DamageBench::Matches(bench.Boxes()[1], -50.0, 50.0));
}

// 같은 그림이 돌아오면 다시 그리지 않지만, 뒷면을 그리는지가 바뀌면 다른 그림이다.
TEST(VirtualTextureSceneDamage_BackFacesAreAnotherPicture) {
    DamageBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(DamageBench::Painted(InstanceAddOf(0, TranslationOf(0.0)))));
    RenderInstanceAdd add = DamageBench::Painted(InstanceAddOf(0, TranslationOf(0.0)));
    for (const bool drawsBackFaces : {false, true}) {
        const RenderInstanceId old = add.id;
        add.id = InstanceId(0, drawsBackFaces ? 3 : 2);
        add.desc.drawBackFaces = drawsBackFaces;
        SceneChangeList changes;
        changes.removes = Span<const RenderInstanceId>(&old, 1);
        changes.adds = Span<const RenderInstanceAdd>(&add, 1);
        REQUIRE(bench.Step(changes));
        CHECK(bench.Boxes().IsEmpty() == !drawsBackFaces);
    }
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

// 값을 바꾼 쪽이 다시 그리게 한 뒤에 텍스처의 그림이 바뀌면(늦게 올라왔거나 다시 저장했다) 렌더러가
// 스스로 다시 그린다. 가상 텍스처에 내는 출력이 없는 머티리얼은 그릴 것이 없다. 화면에 그리지 않는
// LOD의 머티리얼도 같다.
TEST(VirtualTextureSceneDamage_RedrawsWhenATextureArrivesLate) {
    constexpr RenderMaterialId PaintId{SlotHandle{1, 1}};
    for (const uint8 outputs : {uint8{0}, uint8{1}}) {
        for (const bool isListedLod : {false, true}) {
            DamageBench bench;
            REQUIRE(bench.ready && bench.meshes.Add(BoxMeshId(1), bench.mesh.desc));
            TestMaterialOptions options;
            options.usesTexture = true;
            options.virtualTextureOutputs = outputs;
            TestMaterial paint(bench.allocator, options);
            REQUIRE(paint.ready && bench.materials.table.Add(PaintId, paint.Desc()));
            REQUIRE(bench.Add(DamageBench::Painted(InstanceAddOf(0, TranslationOf(0.0)))));
            if (isListedLod) {
                const RenderVirtualTextureLod lods[] = {
                    {0, BoxMeshId(0), DrawSectionMaterials},
                    {1, BoxMeshId(1), Span<const RenderMaterialId>(&PaintId, 1)}};
                REQUIRE(bench.SendLods(InstanceId(0), lods));
            } else {
                const RenderMaterialAssignment assignment{InstanceId(0), 0, PaintId};
                SceneChangeList assigned;
                assigned.materialAssignments = Span<const RenderMaterialAssignment>(&assignment, 1);
                REQUIRE(bench.Step(assigned));
            }

            RenderMaterialUpdate update;
            update.id = PaintId;
            update.parameters = paint.parameters.View();
            update.textures = paint.textures.View();
            update.textureExtents = paint.textureExtents.View();
            // 텍스처를 바꾼 값 갱신이다. 다시 그리게 하는 것은 값을 바꾼 쪽의 몫이다.
            paint.textures[0] = RenderTextureRef{SlotHandle{8, 1}};
            REQUIRE(bench.materials.table.Update(update));
            REQUIRE(bench.Step());
            CHECK(bench.Boxes().IsEmpty());

            paint.textures[0] = RenderTextureRef{SlotHandle{9, 1}};
            update.lateTextureRevision = 1;
            REQUIRE(bench.materials.table.Update(update));
            REQUIRE(bench.Step());
            CHECK(outputs != 0 ? bench.IsOne(-50.0, 50.0) : bench.Boxes().IsEmpty());
            // 번호가 그대로면 다시 그리지 않는다.
            REQUIRE(bench.materials.table.Update(update));
            REQUIRE(bench.Step());
            CHECK(bench.Boxes().IsEmpty());
        }
    }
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

    // 묶음의 상자는 float로 모으므로 밖으로 조금 크다.
    REQUIRE(bench.UpdateGroup(many.View()));
    REQUIRE(bench.Boxes().Size() == 1);
    const Box<double> all = bench.Boxes()[0].box;
    constexpr double End = 1000.0 * (SlotCount - 1) + 50.0;
    CHECK(all.min.x <= -50.0 && all.min.x > -51.0);
    CHECK(all.max.x >= End && all.max.x < End + 1.0);
}

// 카메라가 LOD를 바꾸면 다른 메시의 새 행이 되지만, 목록이 같으면 페이지의 그림은 같다. 목록이
// 없으면 옛 그림과 새 그림을 모두 다시 그린다.
TEST(VirtualTextureSceneDamage_LodListsHideTheCameraLod) {
    DamageBench bench;
    REQUIRE(bench.ready && bench.meshes.Add(BoxMeshId(1), bench.mesh.desc));
    const RenderVirtualTextureLod lods[] = {{0, BoxMeshId(0), DrawSectionMaterials},
                                            {1, BoxMeshId(1), DrawSectionMaterials}};
    REQUIRE(bench.Add(DamageBench::Painted(InstanceAddOf(0, TranslationOf(0.0)))));
    REQUIRE(bench.SendLods(InstanceId(0), lods));
    CHECK(bench.Boxes().Size() == 1);
    CHECK(bench.meshes.UserCount(BoxMeshId(0)) == 2 && bench.meshes.UserCount(BoxMeshId(1)) == 1);
    REQUIRE(bench.SendLods(InstanceId(0), lods));
    CHECK(bench.Boxes().IsEmpty() && bench.meshes.UserCount(BoxMeshId(1)) == 1);
    REQUIRE(bench.scene.VirtualTextureRows().Lods(0).Size() == 2);
    CHECK(bench.scene.VirtualTextureRows().Lods(0)[1].mesh == BoxMeshId(1));

    // 새 행의 번호는 달라도 된다.
    RenderInstanceAdd coarse = DamageBench::Painted(
        InstanceAddOf(3, TranslationOf(0.0), PlainInstanceFlags, BoxMeshId(1)));
    REQUIRE(bench.Replace(0, 1, coarse, lods));
    CHECK(bench.scene.PendingVirtualTextureDamage().IsEmpty());
    CHECK(bench.meshes.UserCount(BoxMeshId(0)) == 1 && bench.meshes.UserCount(BoxMeshId(1)) == 2);

    // 같은 행 번호를 다시 써도 같다. 자리나 설정이 다르면 다른 그림이다.
    RenderInstanceAdd fine = DamageBench::Painted(InstanceAddOf(3, TranslationOf(0.0)));
    fine.id = InstanceId(3, 2);
    REQUIRE(bench.Replace(3, 1, fine, lods));
    CHECK(bench.scene.PendingVirtualTextureDamage().IsEmpty());
    fine.id = InstanceId(3, 3);
    fine.desc.virtualTexture.lodBias = 1;
    REQUIRE(bench.Replace(3, 2, fine, lods));
    CHECK(!bench.Boxes().IsEmpty());
    coarse.id = InstanceId(3, 4);
    coarse.desc.virtualTexture.lodBias = 1;
    REQUIRE(bench.Replace(3, 3, coarse, {}));
    CHECK(!bench.Boxes().IsEmpty());
    CHECK(bench.scene.VirtualTextureRows().Lods(3).IsEmpty());
    CHECK(bench.meshes.UserCount(BoxMeshId(0)) == 0 && bench.meshes.UserCount(BoxMeshId(1)) == 1);
}

// 빠진 그림 하나는 돌아온 그림 하나와만 맞는다.
TEST(VirtualTextureSceneDamage_ReturnedPicturesMatchOneToOne) {
    DamageBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(DamageBench::Painted(InstanceAddOf(0, TranslationOf(0.0)))));
    REQUIRE(bench.Add(DamageBench::Painted(InstanceAddOf(1, TranslationOf(0.0)))));
    const RenderInstanceId removed[] = {InstanceId(0), InstanceId(1)};
    const RenderInstanceAdd add = DamageBench::Painted(InstanceAddOf(2, TranslationOf(0.0)));
    SceneChangeList changes;
    changes.removes = removed;
    changes.adds = Span<const RenderInstanceAdd>(&add, 1);
    REQUIRE(bench.Step(changes));
    CHECK(bench.IsOne(-50.0, 50.0));

    // 인스턴스 묶음은 자리마다의 값을 견주지 않으므로 늘 다시 그린다.
    REQUIRE(bench.Add(DamageBench::Painted(GroupAddOf(5, Mat4d::Identity()))));
    REQUIRE(bench.UpdateGroup(
        AllSlots(InstanceId(5), GroupValues(4), MakeLinePayload(bench.allocator, 4, 1000.0))));
    const RenderInstanceId group = InstanceId(5);
    const RenderInstanceAdd again =
        DamageBench::Painted(GroupAddOf(5, Mat4d::Identity(), PlainInstanceFlags, 2));
    const RenderInstanceGroupUpdate update =
        AllSlots(InstanceId(5, 2), GroupValues(4), MakeLinePayload(bench.allocator, 4, 1000.0));
    SceneChangeList regrouped;
    regrouped.removes = Span<const RenderInstanceId>(&group, 1);
    regrouped.adds = Span<const RenderInstanceAdd>(&again, 1);
    regrouped.instanceGroupUpdates = Span<const RenderInstanceGroupUpdate>(&update, 1);
    REQUIRE(bench.Step(regrouped));
    CHECK(!bench.Boxes().IsEmpty());
}

// 화면에 그리지 않는 LOD의 머티리얼도 그림이다.
TEST(VirtualTextureSceneDamage_FollowsMaterialsOfListedLods) {
    DamageBench bench;
    REQUIRE(bench.ready && bench.meshes.Add(BoxMeshId(1), bench.mesh.desc));
    TestMaterial distant(bench.allocator, TestMaterialOptions{});
    constexpr RenderMaterialId DistantId{SlotHandle{1, 1}};
    REQUIRE(distant.ready && bench.materials.table.Add(DistantId, distant.Desc()));
    const RenderVirtualTextureLod lods[] = {
        {0, BoxMeshId(0), DrawSectionMaterials},
        {1, BoxMeshId(1), Span<const RenderMaterialId>(&DistantId, 1)}};
    REQUIRE(bench.Add(DamageBench::Painted(InstanceAddOf(0, TranslationOf(0.0)))));
    REQUIRE(bench.SendLods(InstanceId(0), lods));
    CHECK(bench.materials.table.UserCount(DistantId) == 1);
    REQUIRE(bench.Step());
    CHECK(bench.Boxes().IsEmpty());
    REQUIRE(bench.materials.table.Replace(DistantId, distant.Desc()));
    REQUIRE(bench.Step());
    CHECK(bench.IsOne(-50.0, 50.0));

    // 목록을 지우면 인스턴스의 메시로 다시 그리고 사용자를 놓는다.
    REQUIRE(bench.SendLods(InstanceId(0), {}));
    CHECK(bench.IsOne(-50.0, 50.0) && bench.materials.table.UserCount(DistantId) == 0);
    CHECK(bench.meshes.UserCount(BoxMeshId(1)) == 0);
}

// 계약에 맞지 않는 목록은 버리고 앞의 목록을 남긴다.
TEST(VirtualTextureSceneDamage_RefusesBrokenLodLists) {
    DamageBench bench;
    REQUIRE(bench.ready && bench.meshes.Add(BoxMeshId(1), bench.mesh.desc));
    REQUIRE(bench.Add(DamageBench::Painted(InstanceAddOf(0, TranslationOf(0.0)))));
    REQUIRE(bench.Add(InstanceAddOf(1, TranslationOf(0.0))));
    const RenderVirtualTextureLod good[] = {{0, BoxMeshId(0), DrawSectionMaterials},
                                            {2, BoxMeshId(1), DrawSectionMaterials}};
    REQUIRE(bench.SendLods(InstanceId(0), good));
    REQUIRE(bench.scene.ContractViolations() == 0);

    constexpr RenderMaterialId Missing{SlotHandle{40, 1}};
    const RenderVirtualTextureLod sameLod[] = {good[0], {0, BoxMeshId(1), DrawSectionMaterials}};
    const RenderVirtualTextureLod noMesh[] = {{0, BoxMeshId(9), DrawSectionMaterials}};
    const RenderVirtualTextureLod noSections[] = {{0, BoxMeshId(0), {}}};
    const RenderVirtualTextureLod noMaterial[] = {
        {0, BoxMeshId(0), Span<const RenderMaterialId>(&Missing, 1)}};
    RenderVirtualTextureLod tooMany[RenderMaxVirtualTextureLods + 1];
    for (usize lod = 0; lod < RenderMaxVirtualTextureLods + 1; ++lod) {
        tooMany[lod] = {static_cast<uint32>(lod), BoxMeshId(0), DrawSectionMaterials};
    }

    const RenderVirtualTextureLods broken[] = {
        {InstanceId(0), sameLod},    {InstanceId(0), noMesh},  {InstanceId(0), noSections},
        {InstanceId(0), noMaterial}, {InstanceId(0), tooMany}, {InstanceId(1), good},
        {InstanceId(0, 7), good}};
    SceneChangeList changes;
    changes.virtualTextureLods = broken;
    REQUIRE(bench.Step(changes));
    CHECK(bench.scene.ContractViolations() == 7);
    CHECK(bench.scene.PendingVirtualTextureDamage().IsEmpty());
    REQUIRE(bench.scene.VirtualTextureRows().Lods(0).Size() == 2);
    CHECK(bench.scene.VirtualTextureRows().Lods(0)[1].lod == 2);
    CHECK(bench.meshes.UserCount(BoxMeshId(0)) == 3 && bench.meshes.UserCount(BoxMeshId(1)) == 1);
}

// 곡선이 같은 새 행은 그림이 같다.
TEST(VirtualTextureSceneDamage_SameSplineReturns) {
    DamageBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(DamageBench::Painted(SplineAddOf(0, Mat4d::Identity(), BentSpline(400.0f)))));
    RenderInstanceAdd again =
        DamageBench::Painted(SplineAddOf(0, Mat4d::Identity(), BentSpline(400.0f)));
    again.id = InstanceId(0, 2);
    REQUIRE(bench.Replace(0, 1, again, {}));
    CHECK(bench.scene.PendingVirtualTextureDamage().IsEmpty());
    again = DamageBench::Painted(SplineAddOf(0, Mat4d::Identity(), BentSpline(300.0f)));
    again.id = InstanceId(0, 3);
    REQUIRE(bench.Replace(0, 2, again, {}));
    CHECK(!bench.Boxes().IsEmpty());
}

} // namespace virtual_texture_scene_damage_tests_file
