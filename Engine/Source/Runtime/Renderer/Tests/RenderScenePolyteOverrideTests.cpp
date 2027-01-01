#include "PolyteOverrideBench.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Span.h>
#include <RenderData/RenderInstanceLods.h>
#include <Renderer/DistanceFieldScene.h>
#include <Renderer/PolyteSectionTable.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/PolyteShadingLayout.h>
#include <Shared/PolyteVisibilityLayout.h>
#include <TestSupport/Test.h>

// 장면이 Polyte 대체 머티리얼을 받고 판정하는 시험이다(Docs/Design/Polyte 12.3절).
using namespace rocks;
using namespace rocks::render;

namespace render_scene_polyte_override_tests_file {

using Bench = polyte_scene_test::PolyteOverrideBench;
using renderer_test::BoxMeshId;
using renderer_test::DrawMaterialId;
using renderer_test::InstanceId;
using renderer_test::PlainInstanceFlags;

constexpr PolyteOverrideRules Allowed{true, true, true};
constexpr PolyteOverrideRules Disabled{false, true, true};

// items에서 section의 pass 항목을 찾는다. 없으면 null이다.
const DrawItemKey* FindItem(Span<const DrawItemKey> items, MeshPass pass,
                            uint32 section = 0) noexcept {
    for (const DrawItemKey& item : items) {
        if (item.pass == pass && item.section == section) {
            return &item;
        }
    }

    return nullptr;
}

bool ShadesWith(Span<const DrawItemKey> items, RenderMaterialId material,
                uint32 section = 0) noexcept {
    const DrawItemKey* const item = FindItem(items, MeshPass::BasePass, section);
    return item != nullptr && item->material == material;
}

// 행의 GPU Scene 항목에 적힌 Polyte 메시 행 + 1이다. 이번 Step이 올리지 않았으면 -1이다.
float UploadedPolyteRow(const Bench& bench, uint32 index) noexcept {
    const uint32 gpuRow = bench.gpu.GpuRowOf(index);
    for (const GpuSceneUploadRange& range : bench.gpu.UploadRanges()) {
        if (gpuRow >= range.firstRow && gpuRow < range.firstRow + range.rowCount) {
            const usize at =
                range.firstFloat4 + usize{gpuRow - range.firstRow} * GpuSceneInstanceFloat4Count;
            return bench.gpu.UploadData()[at + GpuSceneWorldOffsetFloat4].z;
        }
    }

    return -1.0f;
}

// 대체가 없는 행은 두 목록이 같은 자리다. 모든 칸이 null인 목록도 같다.
TEST(RenderScene_PolyteOverride_EmptyListChangesNothing) {
    Bench bench;
    REQUIRE(bench.ready && bench.AddWith(0, DrawMaterialId, {}));
    REQUIRE(bench.AddLists(1, renderer_test::DrawSectionMaterials, {}, PlainInstanceFlags, 0));
    for (uint32 row = 0; row < 2; ++row) {
        CHECK(!bench.scene.UsesPolyteOverride(row));
        CHECK(bench.scene.PolyteSectionMaterials(row).IsEmpty());
        CHECK(bench.scene.PolyteDrawItems(row).Data() == bench.scene.DrawItems(row).Data());
        CHECK(bench.scene.IndirectDrawItems(row).Data() == bench.scene.DrawItems(row).Data());
        CHECK(bench.scene.PolyteMaterialsOf(row) == PolyteMaterials::Opaque);
    }
}

// 판정은 Polyte가 실제로 쓸 머티리얼로 한다. 보통 메시의 항목은 늘 원래 머티리얼이다.
TEST(RenderScene_PolyteOverride_DecidesTheVerdict) {
    struct Case {
        RenderMaterialId original;
        RenderMaterialId polyteMaterial;
        PolyteMaterials verdict;
        MeshPass originalPass;
    };

    const Case cases[] = {
        {Bench::TranslucentId, DrawMaterialId, PolyteMaterials::Opaque, MeshPass::Translucent},
        {Bench::TranslucentId, Bench::MaskedId, PolyteMaterials::Masked, MeshPass::Translucent},
        {Bench::WaterId, DrawMaterialId, PolyteMaterials::Opaque, MeshPass::SingleLayerWater},
        {Bench::SkyId, DrawMaterialId, PolyteMaterials::Opaque, MeshPass::Sky},
        {Bench::VolumeId, DrawMaterialId, PolyteMaterials::Opaque, MeshPass::VolumetricFogVoxelize},
        {Bench::MaskedId, DrawMaterialId, PolyteMaterials::Opaque, MeshPass::BasePass},
        {DrawMaterialId, Bench::TranslucentId, PolyteMaterials::Unsupported, MeshPass::BasePass},
        {DrawMaterialId, Bench::VolumeId, PolyteMaterials::Unsupported, MeshPass::BasePass},
        {Bench::TranslucentId, Bench::TranslucentId, PolyteMaterials::Unsupported,
         MeshPass::Translucent}};
    for (const Case& value : cases) {
        Bench bench;
        REQUIRE(bench.ready && bench.AddWith(0, value.original, value.polyteMaterial));
        const RenderScene& scene = bench.scene;
        const bool uses = value.verdict != PolyteMaterials::Unsupported;
        CHECK(scene.PolyteMaterialsOf(0) == value.verdict && scene.UsesPolyteOverride(0) == uses);
        const DrawItemKey* const drawn = FindItem(scene.DrawItems(0), value.originalPass);
        REQUIRE(drawn != nullptr);
        CHECK(drawn->material == value.original);
        CHECK(ShadesWith(scene.PolyteDrawItems(0), value.polyteMaterial) == uses);
        CHECK(FindItem(scene.PolyteDrawItems(0), value.originalPass) == nullptr ||
              value.originalPass == MeshPass::BasePass);
        // 카드와 voxel은 쓸 수 없는 대체를 보지 않는다.
        CHECK((scene.IndirectDrawItems(0).Data() ==
               (uses ? scene.PolyteDrawItems(0) : scene.DrawItems(0)).Data()));
        CHECK(UploadedPolyteRow(bench, 0) ==
              (uses ? static_cast<float>(bench.PolyteRow() + 1) : 0.0f));
    }
}

// null인 칸은 원래 머티리얼을 쓴다. 판정은 섞인 목록 전체로 한다.
TEST(RenderScene_PolyteOverride_OneSection) {
    Bench bench;
    const RenderMaterialId originals[] = {DrawMaterialId, Bench::TranslucentId};
    const RenderMaterialId second[] = {{}, Bench::MaskedId};
    const RenderMaterialId first[] = {Bench::MaskedId, {}};
    REQUIRE(bench.ready && bench.AddLists(0, originals, second));
    CHECK(bench.scene.PolyteMaterialsOf(0) == PolyteMaterials::Masked);
    CHECK(ShadesWith(bench.scene.PolyteDrawItems(0), DrawMaterialId, 0));
    CHECK(ShadesWith(bench.scene.PolyteDrawItems(0), Bench::MaskedId, 1));
    CHECK(FindItem(bench.scene.PolyteDrawItems(0), MeshPass::PositionDepth, 0) != nullptr);
    CHECK(FindItem(bench.scene.PolyteDrawItems(0), MeshPass::MaterialDepth, 1) != nullptr);

    // 반투명 section에 대체가 없으면 그릴 수 없다.
    REQUIRE(bench.AddLists(1, originals, first));
    CHECK(bench.scene.PolyteMaterialsOf(1) == PolyteMaterials::Unsupported);
    CHECK(!bench.scene.UsesPolyteOverride(1));

    // 숨긴 section은 판정에 들지 않는다.
    const uint8 states[] = {0, RenderSectionHidden};
    const RenderInstanceSectionStates update{InstanceId(1), states};
    SceneChangeList changes;
    changes.sectionStateUpdates = Span<const RenderInstanceSectionStates>(&update, 1);
    REQUIRE(bench.Step(changes));
    CHECK(bench.scene.UsesPolyteOverride(1) && bench.scene.PolyteDrawItems(1).Size() == 2);
}

// Polyte로 그리지 않을 물체는 대체를 쓰지 않는다. 카드와 거리장도 원래 머티리얼로 남는다.
TEST(RenderScene_PolyteOverride_RulesAndFlags) {
    Bench bench;
    REQUIRE(bench.ready && bench.AddWith(0, Bench::TranslucentId, Bench::MaskedId));
    REQUIRE(bench.AddWith(1, Bench::TranslucentId, DrawMaterialId, PlainInstanceFlags,
                          Bench::PlainMesh));
    const RenderScene& scene = bench.scene;
    CHECK(scene.UsesPolyteOverride(0));
    // Polyte가 없는 메시다.
    CHECK(!scene.UsesPolyteOverride(1));
    CHECK(scene.PolyteMaterialsOf(1) == PolyteMaterials::Unsupported);

    REQUIRE(bench.StepWith({true, false, true}));
    CHECK(!scene.UsesPolyteOverride(0) && !scene.HasDistanceFieldMaterials(0));
    CHECK(scene.PolyteMaterialsOf(0) == PolyteMaterials::Masked);
    CHECK(scene.IndirectDrawItems(0).Data() == scene.DrawItems(0).Data());
    REQUIRE(bench.SetFlags(0, PlainInstanceFlags | RenderInstancePolyteForceMasked));
    CHECK(scene.UsesPolyteOverride(0) && scene.HasDistanceFieldMaterials(0));
    REQUIRE(bench.SetFlags(0, PlainInstanceFlags));
    CHECK(!scene.UsesPolyteOverride(0));

    REQUIRE(bench.StepWith(Allowed));
    CHECK(scene.UsesPolyteOverride(0));
    REQUIRE(bench.SetFlags(0, PlainInstanceFlags | RenderInstanceNoPolyte));
    CHECK(!scene.UsesPolyteOverride(0));
    CHECK(scene.PolyteMaterialsOf(0) == PolyteMaterials::Unsupported);
    REQUIRE(bench.SetFlags(0, PlainInstanceFlags));
    CHECK(scene.UsesPolyteOverride(0));
}

// 설정이 바뀌면 대체 목록이 있는 행만 다시 만들고, 그 행의 판정, 거리장, 카드, GPU Scene 항목이
// 함께 바뀐다.
TEST(RenderScene_PolyteOverride_RulesRebuildOnlyTheirRows) {
    Bench bench;
    REQUIRE(bench.ready && bench.AddWith(0, Bench::TranslucentId, DrawMaterialId));
    REQUIRE(bench.AddWith(1, DrawMaterialId, {}));
    const RenderScene& scene = bench.scene;
    CHECK(scene.HasDistanceFieldMaterials(0) && IsDistanceFieldRow(scene, 0));
    for (const bool enabled : {false, true}) {
        const uint64 rebuilds = scene.DrawItemRebuilds();
        const uint64 stamp = scene.IndirectStamp(0);
        const uint64 plainStamp = scene.IndirectStamp(1);
        const uint64 revision = scene.MaterialRevision(0);
        REQUIRE(bench.StepWith(enabled ? Allowed : Disabled));
        CHECK(scene.DrawItemRebuilds() == rebuilds + 1);
        CHECK(scene.IndirectStamp(0) > stamp && scene.IndirectStamp(1) == plainStamp);
        CHECK(scene.MaterialRevision(0) == revision + 1);
        REQUIRE(scene.DirtyRows().Size() == 1);
        CHECK(scene.DirtyRows()[0] == 0);
        CHECK(scene.UsesPolyteOverride(0) == enabled);
        CHECK(IsDistanceFieldRow(scene, 0) == enabled);
        CHECK(UploadedPolyteRow(bench, 0) ==
              (enabled ? static_cast<float>(bench.PolyteRow() + 1) : 0.0f));

        // 같은 규칙을 다시 주면 아무것도 하지 않는다.
        REQUIRE(bench.StepWith(enabled ? Allowed : Disabled));
        CHECK(scene.DrawItemRebuilds() == rebuilds + 1 && scene.DirtyRows().IsEmpty());
    }
}

// 준비되지 않은 대체를 기다리는 동안 원래 머티리얼로 그린다. 장면의 대기 수에는 들지 않는다.
TEST(RenderScene_PolyteOverride_WaitsForTheMaterial) {
    Bench bench;
    bench.materials.context.texture = RenderResourceState::Pending;
    REQUIRE(bench.ready);
    // 판정을 다시 하게 한다.
    bench.materials.table.SetContext(&bench.materials.context.context);
    REQUIRE(bench.AddWith(0, Bench::TranslucentId, Bench::TexturedId));
    const RenderScene& scene = bench.scene;
    CHECK(!scene.UsesPolyteOverride(0) && !scene.HasDistanceFieldMaterials(0));
    CHECK(scene.PolyteMaterialsOf(0) == PolyteMaterials::Unsupported);
    CHECK(FindItem(scene.DrawItems(0), MeshPass::Translucent) != nullptr);
    CHECK(scene.WaitingSections() == 0 && scene.MissingDefaultSections() == 0);
    CHECK(!scene.HasWaitingIndirectSections(0));

    const uint64 stamp = scene.IndirectStamp(0);
    bench.materials.context.texture = RenderResourceState::Ready;
    REQUIRE(bench.Step());
    CHECK(scene.UsesPolyteOverride(0) && scene.HasDistanceFieldMaterials(0));
    CHECK(scene.IndirectStamp(0) > stamp);
    CHECK(ShadesWith(scene.IndirectDrawItems(0), Bench::TexturedId));
    CHECK(UploadedPolyteRow(bench, 0) == static_cast<float>(bench.PolyteRow() + 1));
}

// 원래 머티리얼을 기다려도 대체가 준비되었으면 Polyte와 카드는 기다리지 않는다.
TEST(RenderScene_PolyteOverride_DrawsBeforeTheOriginal) {
    Bench bench;
    bench.materials.context.texture = RenderResourceState::Pending;
    REQUIRE(bench.ready);
    bench.materials.table.SetContext(&bench.materials.context.context);
    REQUIRE(bench.AddWith(0, Bench::TexturedId, DrawMaterialId));
    CHECK(bench.scene.HasWaitingSections(0) && bench.scene.WaitingSections() == 1);
    CHECK(bench.scene.UsesPolyteOverride(0) && !bench.scene.HasWaitingIndirectSections(0));
    CHECK(ShadesWith(bench.scene.PolyteDrawItems(0), DrawMaterialId));
}

// 메시가 그릴 수 없는 대체는 원래 머티리얼로 돌아가고, 엔진 기본 머티리얼로 바꾸지 않는다. Polyte
// 셰이더가 없는 대체도 대체 메시로 그리고 카드는 원래 머티리얼이다.
TEST(RenderScene_PolyteOverride_UnusableMaterials) {
    Bench bench;
    REQUIRE(bench.ready && bench.materials.table.SetEngineDefault(DrawMaterialId));
    REQUIRE(bench.AddWith(0, Bench::TwoSidedId, Bench::DecalId));
    CHECK(bench.scene.PolyteMaterialsOf(0) == PolyteMaterials::Unsupported);
    CHECK(!bench.scene.UsesPolyteOverride(0) && bench.scene.MissingDefaultSections() == 0);
    CHECK(ShadesWith(bench.scene.DrawItems(0), Bench::TwoSidedId));
    CHECK(ShadesWith(bench.scene.IndirectDrawItems(0), Bench::TwoSidedId));

    REQUIRE(bench.AddWith(1, Bench::TwoSidedId, Bench::MaskedId));
    REQUIRE(bench.Sections() != nullptr);
    CHECK(bench.scene.UsesPolyteOverride(1) && bench.Sections()->IsDrawable(1));
    bench.materials.context.polyteShaders = false;
    bench.materials.table.SetContext(&bench.materials.context.context);
    REQUIRE(bench.Step());
    CHECK(!bench.scene.UsesPolyteOverride(1) && !bench.Sections()->IsDrawable(1));
    CHECK(ShadesWith(bench.scene.IndirectDrawItems(1), Bench::TwoSidedId));
}

// 그릴 수 없는 Volume section은 엔진 기본 머티리얼로 골라져도 Polyte로 그리지 않는다. 다른
// section의 대체도 쓰지 않는다.
TEST(RenderScene_PolyteOverride_BrokenVolumeSection) {
    Bench bench;
    REQUIRE(bench.ready && bench.materials.table.SetEngineDefault(DrawMaterialId));
    const RenderMaterialId originals[] = {Bench::TranslucentId, Bench::VolumeId};
    const RenderMaterialId overrides[] = {DrawMaterialId, {}};
    bench.materials.context.terrainOnlyBundle =
        bench.materials.table.Find(Bench::VolumeId)->bundleId;
    REQUIRE(bench.materials.context.terrainOnlyBundle != 0);
    bench.materials.table.SetContext(&bench.materials.context.context);
    REQUIRE(bench.AddLists(0, originals, overrides));
    const MeshSectionMaterial chosen =
        ChooseMeshSectionMaterial(bench.materials.table, Bench::VolumeId, false);
    CHECK(chosen.choice == SectionMaterialChoice::EngineDefault);
    CHECK(bench.scene.PolyteMaterialsOf(0) == PolyteMaterials::Unsupported);
    CHECK(!bench.scene.UsesPolyteOverride(0));
}

// 어느 쪽으로 그릴지는 view마다 다르므로 움직임은 큰 쪽이다. 광선은 원래 머티리얼만 본다.
TEST(RenderScene_PolyteOverride_MotionCoversBoth) {
    struct Case {
        RenderMaterialId original;
        RenderMaterialId polyteMaterial;
        bool active;
        bool rayActive;
        float extent;
        bool pixelAnimation;
    };

    const Case cases[] = {
        {Bench::NearOffsetId, Bench::FarOffsetId, true, true, Bench::FarOffset, false},
        {Bench::FarOffsetId, Bench::NearOffsetId, true, true, Bench::FarOffset, false},
        {DrawMaterialId, Bench::NearOffsetId, true, false, Bench::NearOffset, false},
        {Bench::NearOffsetId, DrawMaterialId, true, true, Bench::NearOffset, false},
        // 제한이 없는 쪽이 가장 크다.
        {Bench::NearOffsetId, Bench::WorldOffsetId, true, true, 0.0f, false},
        {Bench::WorldOffsetId, Bench::NearOffsetId, true, true, 0.0f, false},
        {DrawMaterialId, Bench::AnimatedId, false, false, 0.0f, true},
        {Bench::AnimatedId, DrawMaterialId, false, false, 0.0f, true},
        // 쓸 수 없는 대체는 어느 view도 그리지 않는다.
        {Bench::NearOffsetId, Bench::TranslucentId, true, true, Bench::NearOffset, false}};
    for (const Case& value : cases) {
        Bench bench;
        REQUIRE(bench.ready && bench.AddWith(0, value.original, value.polyteMaterial));
        const RenderScene& scene = bench.scene;
        CHECK(scene.WorldOffsetActive(0) == value.active);
        CHECK(scene.RayWorldOffsetActive(0) == value.rayActive);
        CHECK(scene.WorldOffsetExtent(0) == value.extent && scene.BoundsPad(0) == value.extent);
        CHECK(scene.WorldBounds(0).boxExtent.x ==
              scene.MeshBounds(0).boxExtent.x + static_cast<double>(value.extent));
        CHECK(scene.HasUnboundedWorldOffset(0) == (value.active && value.extent == 0.0f));
        CHECK(scene.HasPixelAnimation(0) == value.pixelAnimation);
    }
}

// 대체는 행의 메시에만 있다. 묶음의 다른 LOD는 자기 메시를 원래 머티리얼로 그리고, 행 전체의 값에만
// 든다(Docs/Design/Renderer 55.6절).
TEST(RenderScene_PolyteOverride_InstanceLodsKeepTheirMaterials) {
    struct Case {
        RenderMaterialId polyteMaterial;
        float firstExtent;
        float extent;
    };

    const Case cases[] = {{Bench::NearOffsetId, Bench::NearOffset, Bench::FarOffset},
                          // 제한이 없는 쪽이 가장 크다.
                          {Bench::WorldOffsetId, 0.0f, 0.0f}};
    const RenderMaterialId first[] = {DrawMaterialId};
    const RenderMaterialId second[] = {Bench::FarOffsetId};
    const RenderMeshId coarse = BoxMeshId(Bench::PlainMesh);
    const RenderInstanceLod lods[] = {{0, BoxMeshId(0), first, 1.0f}, {1, coarse, second, 0.3f}};
    const RenderInstanceLods list{InstanceId(0), lods};
    for (const Case& value : cases) {
        Bench bench;
        REQUIRE(bench.ready && bench.AddGroup(0, DrawMaterialId, 2, 100.0));
        SceneChangeList changes;
        changes.instanceLods = Span<const RenderInstanceLods>(&list, 1);
        REQUIRE(bench.Step(changes));
        REQUIRE(bench.AssignWith(0, 0, DrawMaterialId, value.polyteMaterial));
        const RenderScene& scene = bench.scene;
        REQUIRE(scene.UsesPolyteOverride(0) && scene.DrawLodCount(0) == 2);
        CHECK(scene.FirstLodWorldOffsetActive(0) && scene.WorldOffsetActive(0));
        CHECK(scene.FirstLodWorldOffsetExtent(0) == value.firstExtent);
        CHECK(scene.WorldOffsetExtent(0) == value.extent);
        CHECK(!scene.RayWorldOffsetActive(0));
        const DrawItemKey* const drawn = FindItem(scene.LodDrawItems(0, 1), MeshPass::BasePass);
        REQUIRE(drawn != nullptr);
        CHECK(drawn->mesh == coarse && drawn->material == Bench::FarOffsetId);
        CHECK(ShadesWith(scene.LodDrawItems(0, 0), DrawMaterialId));
        CHECK(ShadesWith(scene.PolyteDrawItems(0), value.polyteMaterial));

        // 대체를 끄면 첫 LOD에는 움직임이 없다.
        REQUIRE(bench.StepWith(Disabled));
        CHECK(!scene.FirstLodWorldOffsetActive(0) && scene.FirstLodWorldOffsetExtent(0) == 0.0f);
        CHECK(scene.WorldOffsetExtent(0) == Bench::FarOffset);
    }
}

// 두 목록의 사용자를 모두 센다. 같은 머티리얼이 양쪽에 있으면 둘이다.
TEST(RenderScene_PolyteOverride_CountsUsers) {
    Bench bench;
    const RenderMaterialId originals[] = {Bench::TwoSidedId, Bench::MaskedId};
    const RenderMaterialId overrides[] = {Bench::MaskedId, Bench::AnimatedId};
    REQUIRE(bench.ready && bench.AddLists(0, originals, overrides));
    CHECK(bench.UsersOf(Bench::TwoSidedId) == 1 && bench.UsersOf(Bench::MaskedId) == 2 &&
          bench.UsersOf(Bench::AnimatedId) == 1);

    // 적용되지 않는 목록도 머티리얼을 잡고 있다.
    REQUIRE(bench.StepWith(Disabled));
    CHECK(bench.UsersOf(Bench::AnimatedId) == 1);
    REQUIRE(bench.StepWith(Allowed));

    RenderInstanceMeshUpdate update;
    update.id = InstanceId(0);
    update.mesh = BoxMeshId();
    update.sectionMaterials = Span<const RenderMaterialId>(&originals[1], 1);
    update.polyteSectionMaterials = Span<const RenderMaterialId>(&overrides[1], 1);
    SceneChangeList changes;
    changes.meshUpdates = Span<const RenderInstanceMeshUpdate>(&update, 1);
    REQUIRE(bench.Step(changes));
    CHECK(bench.UsersOf(Bench::TwoSidedId) == 0 && bench.UsersOf(Bench::MaskedId) == 1 &&
          bench.UsersOf(Bench::AnimatedId) == 1);
    CHECK(ShadesWith(bench.scene.PolyteDrawItems(0), Bench::AnimatedId));

    // 목록을 비운 교체는 앞의 대체를 없앤다.
    update.polyteSectionMaterials = {};
    REQUIRE(bench.Step(changes));
    CHECK(bench.UsersOf(Bench::AnimatedId) == 0 && !bench.scene.UsesPolyteOverride(0));
    CHECK(bench.scene.PolyteDrawItems(0).Data() == bench.scene.DrawItems(0).Data());

    REQUIRE(bench.AddLists(1, originals, overrides) && bench.Remove(1));
    CHECK(bench.UsersOf(Bench::MaskedId) == 1 && bench.UsersOf(Bench::AnimatedId) == 0);
}

// 배정은 section의 원래 머티리얼과 대체를 함께 바꾼다. 대체가 없던 행도 받는다.
TEST(RenderScene_PolyteOverride_Assignment) {
    Bench bench;
    const RenderMaterialId originals[] = {DrawMaterialId, Bench::TranslucentId};
    REQUIRE(bench.ready && bench.AddLists(0, originals, {}));
    const RenderScene& scene = bench.scene;
    CHECK(scene.PolyteMaterialsOf(0) == PolyteMaterials::Unsupported);

    // 원래 머티리얼은 그대로이고 대체만 바뀌는 배정이다.
    REQUIRE(bench.AssignWith(0, 1, Bench::TranslucentId, Bench::MaskedId));
    REQUIRE(scene.PolyteSectionMaterials(0).Size() == 2);
    CHECK(scene.PolyteSectionMaterials(0)[0].IsNull());
    CHECK(scene.PolyteSectionMaterials(0)[1] == Bench::MaskedId);
    CHECK(scene.UsesPolyteOverride(0) && bench.UsersOf(Bench::MaskedId) == 1 &&
          bench.UsersOf(Bench::TranslucentId) == 1);
    const uint64 rebuilds = scene.DrawItemRebuilds();
    REQUIRE(bench.AssignWith(0, 1, Bench::TranslucentId, Bench::MaskedId));
    CHECK(scene.DrawItemRebuilds() == rebuilds);

    // 마지막 대체를 지우면 목록이 비고, 설정을 바꿔도 다시 만들지 않는다.
    REQUIRE(bench.AssignWith(0, 1, Bench::TwoSidedId, {}));
    CHECK(scene.PolyteSectionMaterials(0).IsEmpty() && bench.UsersOf(Bench::MaskedId) == 0);
    CHECK(scene.PolyteMaterialsOf(0) == PolyteMaterials::Opaque && !scene.UsesPolyteOverride(0));
    const uint64 cleared = scene.DrawItemRebuilds();
    REQUIRE(bench.StepWith(Disabled));
    CHECK(scene.DrawItemRebuilds() == cleared);
}

// 계약을 어긴 목록은 원래 목록과 같은 규칙으로 거부한다.
TEST(RenderScene_PolyteOverride_Refusals) {
    Bench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId original[] = {DrawMaterialId};
    const RenderMaterialId tooMany[] = {DrawMaterialId, DrawMaterialId};
    const RenderMaterialId dead[] = {RenderMaterialId{SlotHandle{90, 1}}};
    uint64 violations = bench.scene.ContractViolations();
    REQUIRE(bench.AddLists(0, original, tooMany, PlainInstanceFlags, 0));
    REQUIRE(bench.AddLists(0, original, dead, PlainInstanceFlags, 0));
    REQUIRE(bench.AddWith(0, DrawMaterialId, Bench::MaskedId,
                          PlainInstanceFlags | RenderInstancePolyteOnly));
    CHECK(bench.scene.ContractViolations() == violations + 3 && bench.scene.LiveCount() == 0);

    RenderInstanceAdd particles = renderer_test::InstanceAddOf(0, renderer_test::TranslationOf(0));
    particles.desc.kind = RenderInstanceKind::Particles;
    particles.desc.mesh = {};
    particles.desc.sectionMaterials = {};
    particles.desc.polyteSectionMaterials = original;
    SceneChangeList changes;
    changes.adds = Span<const RenderInstanceAdd>(&particles, 1);
    REQUIRE(bench.Step(changes));
    CHECK(bench.scene.ContractViolations() == violations + 4 && bench.scene.LiveCount() == 0);

    // 배정은 그 명령만 버린다.
    REQUIRE(bench.AddWith(0, DrawMaterialId, Bench::MaskedId));
    violations = bench.scene.ContractViolations();
    REQUIRE(bench.AssignWith(0, 0, Bench::TwoSidedId, dead[0]));
    CHECK(bench.scene.ContractViolations() == violations + 1);
    CHECK(bench.scene.SectionMaterials(0)[0] == DrawMaterialId);
    CHECK(bench.scene.PolyteSectionMaterials(0)[0] == Bench::MaskedId);

    // 거부된 메시 교체는 인스턴스를 뺀다.
    RenderInstanceMeshUpdate update;
    update.id = InstanceId(0);
    update.mesh = BoxMeshId();
    update.sectionMaterials = original;
    update.polyteSectionMaterials = tooMany;
    SceneChangeList swap;
    swap.meshUpdates = Span<const RenderInstanceMeshUpdate>(&update, 1);
    REQUIRE(bench.Step(swap));
    CHECK(bench.scene.LiveCount() == 0 && bench.UsersOf(Bench::MaskedId) == 0);
}

// 대체 머티리얼의 값만 바뀌어도 그 행을 다시 만들고 그림자 캐시의 번호가 오른다. 적용되지 않는
// 목록의 머티리얼은 행을 건드리지 않는다.
TEST(RenderScene_PolyteOverride_FollowsItsMaterial) {
    Bench bench;
    REQUIRE(bench.ready && bench.AddWith(0, DrawMaterialId, Bench::NearOffsetId));
    const RenderScene& scene = bench.scene;
    const auto setExtent = [&bench](float extent) noexcept {
        RenderMaterialUpdate update;
        update.id = Bench::NearOffsetId;
        update.maxWorldPositionOffset = extent;
        return bench.materials.table.Update(update).IsOk() && bench.Step();
    };
    uint64 revision = scene.MaterialRevision(0);
    REQUIRE(setExtent(45.0f));
    CHECK(scene.WorldOffsetExtent(0) == 45.0f && scene.MaterialRevision(0) == revision + 1);
    CHECK(scene.DirtyRows().Size() == 1);

    REQUIRE(bench.StepWith(Disabled));
    revision = scene.MaterialRevision(0);
    const uint64 rebuilds = scene.DrawItemRebuilds();
    REQUIRE(setExtent(50.0f));
    CHECK(scene.MaterialRevision(0) == revision && scene.DrawItemRebuilds() == rebuilds);
    REQUIRE(bench.StepWith(Allowed));
    CHECK(scene.WorldOffsetExtent(0) == 50.0f);
}

// 섹션 상태 표의 bin과 비트는 대체 머티리얼의 것이다.
TEST(PolyteSectionTable_StatesFollowTheOverrideMaterials) {
    Bench bench;
    const RenderMaterialId originals[] = {Bench::TwoSidedId, DrawMaterialId};
    const RenderMaterialId overrides[] = {Bench::MaskedId, Bench::DisplacedId};
    REQUIRE(bench.ready && bench.AddLists(0, originals, overrides));
    const PolyteSectionTable* const table = bench.Sections();
    REQUIRE((table != nullptr && table->BinsOf(0).Size() == 2));
    constexpr uint32 StateBits = (1u << polyte_layout::PolyteSectionBinShift) - 1u;
    constexpr uint32 Displaced =
        polyte_layout::PolyteSectionMaterialRaster | polyte_layout::PolyteSectionDisplaced;
    const auto stateOf = [table](uint32 section) noexcept {
        return table->States()[table->StartOf(0) - 1 + section] & StateBits;
    };
    const auto materialOf = [table](uint32 section) noexcept {
        return table->Bins().KeyOf(table->BinsOf(0)[section]).material;
    };
    CHECK(stateOf(0) == polyte_layout::PolyteSectionMaterialRaster && stateOf(1) == Displaced);
    CHECK(materialOf(0) == Bench::MaskedId && materialOf(1) == Bench::DisplacedId);

    REQUIRE(bench.StepWith(Disabled));
    CHECK(stateOf(0) == polyte_layout::PolyteSectionTwoSided && stateOf(1) == 0);
    CHECK(materialOf(0) == Bench::TwoSidedId && materialOf(1) == DrawMaterialId);
}

} // namespace render_scene_polyte_override_tests_file
