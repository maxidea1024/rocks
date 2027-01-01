#include "InstanceLodBench.h"
#include "RendererTestInstances.h"
#include "RendererTestMaterials.h"

#include <Core/Memory/SystemAllocator.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/RenderScene.h>
#include <TestSupport/Test.h>

// 메시 섹션의 castShadow다(Docs/Design/Renderer 26.5절 "섹션의 그림자").
namespace rocks::section_shadow_tests_file {

using namespace renderer_test;
using render::DrawItemKey;
using render::MeshPass;
using render::SceneChangeList;

namespace {

constexpr uint32 Sections = 3;
constexpr render::RenderMeshId MixedMesh{SlotHandle{20, 1}};
constexpr render::RenderMeshId BareMesh{SlotHandle{21, 1}};
constexpr render::RenderMaterialId GlassId{SlotHandle{20, 1}};
constexpr render::RenderMaterialId WaterId{SlotHandle{21, 1}};
constexpr render::RenderMaterialId MaskedId{SlotHandle{22, 1}};
constexpr uint32 ShadowFlags =
    render::RenderInstanceCastShadow | render::RenderInstanceCastVolumetricTranslucentShadow;

TestMaterialOptions OptionsOf(render::RenderMaterialId id) noexcept {
    TestMaterialOptions options;
    if (id == GlassId) {
        options.blendMode = BlendMode::Translucent;
    } else if (id == WaterId) {
        options.shadingModels = 1u << static_cast<uint32>(ShadingModel::SingleLayerWater);
    } else {
        options.blendMode = BlendMode::Masked;
        options.usesOpacityMask = true;
    }

    return options;
}

// MixedMesh는 섹션 셋 가운데 1번만, BareMesh는 셋 모두 그림자를 드리우지 않는다.
struct SectionShadowBench : InstanceLodBench {
    SectionShadowBench() noexcept
        : glass(allocator, OptionsOf(GlassId)), water(allocator, OptionsOf(WaterId)),
          masked(allocator, OptionsOf(MaskedId)) {
        for (uint32 section = 0; section < Sections; ++section) {
            mixedSections[section] = render::RenderMeshSection{section * 12, 12};
            mixedSections[section].castShadow = section != 1;
            bareSections[section] = render::RenderMeshSection{section * 12, 12};
            bareSections[section].castShadow = false;
        }

        render::RenderMeshDesc mixed = mesh;
        mixed.sections = mixedSections;
        render::RenderMeshDesc bare = mesh;
        bare.sections = bareSections;
        ready = ready && glass.ready && water.ready && masked.ready &&
                materials.table.Add(GlassId, glass.Desc()).IsOk() &&
                materials.table.Add(WaterId, water.Desc()).IsOk() &&
                materials.table.Add(MaskedId, masked.Desc()).IsOk() &&
                meshes.Add(MixedMesh, mixed).IsOk() && meshes.Add(BareMesh, bare).IsOk();
    }

    // 섹션 셋이 모두 material인 정적 메시를 행 index에 둔다.
    bool AddMesh(uint32 index, render::RenderMeshId drawn,
                 render::RenderMaterialId material) noexcept {
        const render::RenderMaterialId all[Sections] = {material, material, material};
        render::RenderInstanceAdd add =
            InstanceAddOf(index, Mat4d::Identity(), PlainInstanceFlags | ShadowFlags, drawn);
        add.desc.sectionMaterials = all;
        SceneChangeList changes;
        changes.adds = Span<const render::RenderInstanceAdd>(&add, 1);
        return Apply(changes);
    }

    bool SwapMesh(uint32 index, render::RenderMeshId drawn) noexcept {
        const render::RenderMaterialId all[Sections] = {DrawMaterialId, DrawMaterialId,
                                                        DrawMaterialId};
        render::RenderInstanceMeshUpdate update;
        update.id = InstanceId(index);
        update.mesh = drawn;
        update.sectionMaterials = all;
        update.flags = PlainInstanceFlags | ShadowFlags;
        SceneChangeList changes;
        changes.meshUpdates = Span<const render::RenderInstanceMeshUpdate>(&update, 1);
        return Apply(changes);
    }

    // 항목이 있는 섹션의 bit다.
    uint32 SectionsOf(uint32 row, MeshPass pass) const noexcept {
        uint32 found = 0;
        for (const DrawItemKey& item : scene.DrawItems(row)) {
            found |= item.pass == pass ? 1u << item.section : 0u;
        }

        return found;
    }

    render::RenderMeshSection mixedSections[Sections];
    render::RenderMeshSection bareSections[Sections];
    TestMaterial glass;
    TestMaterial water;
    TestMaterial masked;
};

} // namespace

// 끈 섹션은 그림자 항목만 없다. 화면에는 그대로 그리고 숨김 상태를 바꿔도 되살아나지 않는다.
TEST(SectionShadow_DropsOnlyShadowItems) {
    const struct {
        render::RenderMaterialId material;
        MeshPass shown;
        MeshPass shadow;
    } cases[] = {{DrawMaterialId, MeshPass::BasePass, MeshPass::ShadowDepth},
                 {MaskedId, MeshPass::BasePass, MeshPass::ShadowMaterial},
                 {WaterId, MeshPass::SingleLayerWater, MeshPass::ShadowDepth}};
    for (const auto& entry : cases) {
        SectionShadowBench bench;
        REQUIRE(bench.ready && bench.AddMesh(0, MixedMesh, entry.material));
        CHECK(bench.SectionsOf(0, entry.shown) == 0b111u);
        CHECK(bench.SectionsOf(0, entry.shadow) == 0b101u);
        CHECK((bench.scene.Flags(0) & ShadowFlags) == ShadowFlags);

        const uint8 hidden[Sections] = {render::RenderSectionHidden, render::RenderSectionHidden,
                                        0};
        render::RenderInstanceSectionStates states{InstanceId(0), hidden};
        SceneChangeList changes;
        changes.sectionStateUpdates = Span<const render::RenderInstanceSectionStates>(&states, 1);
        REQUIRE(bench.Apply(changes) && bench.SectionsOf(0, entry.shadow) == 0b100u);
        states.states = {};
        REQUIRE(bench.Apply(changes) && bench.SectionsOf(0, entry.shadow) == 0b101u);
        CHECK(bench.SectionsOf(0, entry.shown) == 0b111u);
    }
}

// 드리우는 섹션이 하나도 없으면 물체가 드리우지 않는 것과 같다. 메시를 바꾸면 다시 정하고, 숨긴
// 섹션은 값이 바뀐 것이 아니다.
TEST(SectionShadow_MeshWithoutCastersClearsTheFlags) {
    SectionShadowBench bench;
    REQUIRE(bench.ready && bench.AddMesh(0, BareMesh, DrawMaterialId));
    constexpr uint32 Rest = (PlainInstanceFlags | ShadowFlags) & ~ShadowFlags;
    CHECK(bench.scene.Flags(0) == Rest);
    CHECK(bench.SectionsOf(0, MeshPass::ShadowDepth) == 0);
    CHECK(bench.SectionsOf(0, MeshPass::BasePass) == 0b111u);

    REQUIRE(bench.SwapMesh(0, MixedMesh));
    CHECK(bench.scene.Flags(0) == (PlainInstanceFlags | ShadowFlags));
    CHECK(bench.scene.DirtyRows().Size() == 1);
    REQUIRE(bench.SwapMesh(0, BareMesh) && bench.scene.Flags(0) == Rest);

    // 지운 행을 다시 쓰면 앞의 값이 남지 않는다.
    const render::RenderInstanceId id = InstanceId(0);
    SceneChangeList changes;
    changes.removes = Span<const render::RenderInstanceId>(&id, 1);
    REQUIRE(bench.Apply(changes));
    render::RenderInstanceAdd add = InstanceAddOf(0, Mat4d::Identity());
    add.id = InstanceId(0, 2);
    changes = {};
    changes.adds = Span<const render::RenderInstanceAdd>(&add, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(bench.scene.Flags(0) == PlainInstanceFlags);
}

// LOD마다 자기 메시의 값을 쓴다. 물체는 어느 LOD 하나만 드리워도 드리운다.
TEST(SectionShadow_EachLodUsesItsOwnMesh) {
    SectionShadowBench bench;
    REQUIRE(bench.ready && bench.Fill());
    const render::RenderInstanceFlagsUpdate flags{GroupId(0), PlainInstanceFlags | ShadowFlags};
    SceneChangeList changes;
    changes.flagUpdates = Span<const render::RenderInstanceFlagsUpdate>(&flags, 1);
    REQUIRE(bench.Apply(changes));
    const render::RenderMaterialId all[Sections] = {DrawMaterialId, DrawMaterialId, DrawMaterialId};
    LodList list;
    list.lods[1].mesh = BareMesh;
    list.lods[1].sectionMaterials = all;
    list.lods[2].mesh = MixedMesh;
    list.lods[2].sectionMaterials = all;
    REQUIRE(bench.SendLods(GroupId(0), list.View()));
    CHECK((bench.scene.Flags(0) & render::RenderInstanceCastShadow) != 0);
    const uint32 expected[] = {0b1u, 0u, 0b101u};
    for (uint32 order = 0; order < 3; ++order) {
        uint32 found = 0;
        for (const DrawItemKey& item : bench.scene.LodDrawItems(0, order)) {
            found |= item.pass == MeshPass::ShadowDepth ? 1u << item.section : 0u;
        }

        CHECK(found == expected[order]);
    }

    // 모든 LOD가 끄면 물체도 드리우지 않는다.
    list.lods[0].mesh = BareMesh;
    list.lods[0].sectionMaterials = all;
    list.lods[2].mesh = BareMesh;
    render::RenderInstanceMeshUpdate first;
    first.id = GroupId(0);
    first.mesh = BareMesh;
    first.sectionMaterials = all;
    first.flags = PlainInstanceFlags | ShadowFlags;
    const render::RenderInstanceLods lods{GroupId(0), list.View()};
    changes = {};
    changes.meshUpdates = Span<const render::RenderInstanceMeshUpdate>(&first, 1);
    changes.instanceLods = Span<const render::RenderInstanceLods>(&lods, 1);
    REQUIRE(bench.Apply(changes));
    CHECK((bench.scene.Flags(0) & ShadowFlags) == 0);

    // 첫 LOD가 꺼도 뒤 LOD 하나가 드리우면 드리운다. 플래그가 바뀐 행은 GPU로 다시 올린다.
    REQUIRE(bench.Apply({}) && bench.scene.DirtyRows().IsEmpty());
    list.lods[2].mesh = MixedMesh;
    REQUIRE(bench.SendLods(GroupId(0), list.View()));
    CHECK((bench.scene.Flags(0) & ShadowFlags) == ShadowFlags);
    CHECK(bench.scene.DirtyRows().Size() == 1);
}

// 메시가 없는 입자 행은 섹션이 없다. 그림자는 묶음이 정하므로 플래그를 그대로 둔다.
TEST(SectionShadow_RowsWithoutSectionsKeepTheFlags) {
    SectionShadowBench bench;
    REQUIRE(bench.ready);
    render::RenderInstanceAdd add;
    add.id = InstanceId(0);
    add.desc.kind = render::RenderInstanceKind::Particles;
    add.desc.localToWorld = Mat4d::Identity();
    add.desc.flags = PlainInstanceFlags | ShadowFlags;
    SceneChangeList changes;
    changes.adds = Span<const render::RenderInstanceAdd>(&add, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(bench.scene.Flags(0) == (PlainInstanceFlags | ShadowFlags));
}

// 물체별 반투명 그림자는 끈 섹션을 빼고, 화면의 반투명은 모두 그린다.
TEST(SectionShadow_TranslucentShadowsSkipTheSection) {
    SectionShadowBench bench;
    REQUIRE(bench.ready && bench.AddMesh(0, MixedMesh, GlassId));
    const uint32 rows[] = {0};
    const bool modes[] = {false, true};
    for (const bool castersOnly : modes) {
        bench.ClearDraws();
        REQUIRE(render::AppendTranslucentBatches(
            bench.scene, bench.gpu, rows, MeshPass::Translucent, Vec3d(0.0, 0.0, 0.0), 1024,
            bench.allocator, bench.indices, bench.batches, nullptr, 0, nullptr, castersOnly));
        uint32 drawn = 0;
        for (const render::InstanceBatch& batch : bench.batches) {
            drawn |= 1u << batch.section;
        }

        CHECK(bench.batches.Size() == (castersOnly ? 2u : 3u));
        CHECK(drawn == (castersOnly ? 0b101u : 0b111u));
    }
}

} // namespace rocks::section_shadow_tests_file
