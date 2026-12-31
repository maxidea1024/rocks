#include "PolyteSceneBench.h"
#include "RadiaTestScene.h"
#include "RendererTestInstances.h"
#include "RendererTestMaterials.h"

#include <Core/Memory/SystemAllocator.h>
#include <RenderData/RenderMeshShapeKey.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RadiaCaptureDraws.h>
#include <Renderer/RenderScene.h>
#include <Renderer/VoxelRowTracker.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 간접 메시의 시험이다(Docs/Design/Renderer 53.14.7절 FU14c): 카드 캡처와 voxel화가 그리는 메시
// 대신 간접 메시를 읽는다, 그리는 LOD만 바뀌면 다시 찍지 않는다, Polyte이면 쓰지 않는다, 맞지 않는
// 갱신은 앞의 것을 남긴다, 할당 실패.
using namespace rocks;

namespace render_indirect_mesh_tests_file {

using render::DrawItemKey;
using render::MeshPass;
using render::RenderInstanceAdd;
using render::RenderInstanceId;
using render::RenderInstanceIndirectMesh;
using render::RenderInstanceMeshUpdate;
using render::RenderMaterialId;
using render::RenderMeshId;
using render::SceneChangeList;
using renderer_test::BoxMeshId;
using renderer_test::DrawMaterialId;
using renderer_test::DrawSectionMaterials;
using renderer_test::InstanceAddOf;
using renderer_test::InstanceId;
using renderer_test::TranslationOf;

namespace {

constexpr uint32 CoarseSections = 3;
constexpr RenderMeshId CoarseMesh{SlotHandle{2, 1}};
constexpr RenderMeshId SkinnedMesh{SlotHandle{3, 1}};
constexpr RenderMeshId MissingMesh{SlotHandle{9, 1}};
constexpr RenderMaterialId MaskedMaterial{SlotHandle{1, 1}};
constexpr RenderMaterialId TranslucentMaterial{SlotHandle{2, 1}};
constexpr RenderMaterialId TexturedMaterial{SlotHandle{3, 1}};
constexpr RenderMaterialId CoarseMaterials[CoarseSections] = {DrawMaterialId, TranslucentMaterial,
                                                              MaskedMaterial};

template <typename T>
Span<const T> One(const T& value) noexcept {
    return Span<const T>(&value, 1);
}

renderer_test::TestMaterialOptions Masked() noexcept {
    renderer_test::TestMaterialOptions options;
    options.blendMode = BlendMode::Masked;
    options.usesOpacityMask = true;
    options.twoSided = true;
    return options;
}

renderer_test::TestMaterialOptions Translucent() noexcept {
    renderer_test::TestMaterialOptions options;
    options.blendMode = BlendMode::Translucent;
    return options;
}

renderer_test::TestMaterialOptions Textured() noexcept {
    renderer_test::TestMaterialOptions options;
    options.usesTexture = true;
    return options;
}

// 메시 0과 1은 카드를 나눠 쓰는 LOD 둘이고, 메시 2는 section 셋의 거친 LOD다.
struct IndirectBench {
    IndirectBench() noexcept
        : coarse(50.0), skinned(50.0, 2), masked(radia.allocator, Masked()),
          translucent(radia.allocator, Translucent()), textured(radia.allocator, Textured()) {
        for (uint32 section = 0; section < CoarseSections; ++section) {
            sections[section] = render::RenderMeshSection{section * 36, 36};
        }

        coarse.desc.sections = Span<const render::RenderMeshSection>(sections, CoarseSections);
        constexpr render::RenderMeshShapeKey Shape{{1, 2}, {3, 4}};
        radia.table.Untrack(0);
        renderer_test::ReadyMaterials& materials = radia.materials;
        ready = radia.ready && masked.ready && translucent.ready && textured.ready &&
                radia.meshes.Add(CoarseMesh, coarse.desc).IsOk() &&
                radia.meshes.Add(SkinnedMesh, skinned.desc).IsOk() &&
                materials.table.Add(MaskedMaterial, masked.Desc()).IsOk() &&
                materials.table.Add(TranslucentMaterial, translucent.Desc()).IsOk() &&
                radia.table.Track(0, radia.cards.desc, Shape).IsOk() &&
                radia.table.Track(1, radia.cards.desc, Shape).IsOk();
    }

    ~IndirectBench() {
        radia.scene.Clear(radia.meshes, radia.materials);
    }

    bool SetIndirect(const RenderInstanceIndirectMesh& update) noexcept {
        SceneChangeList changes;
        changes.indirectMeshes = One(update);
        return radia.Apply(changes);
    }

    // 그리는 메시를 바꾼다.
    bool Draw(RenderMeshId mesh) noexcept {
        RenderInstanceMeshUpdate update;
        update.id = InstanceId(0);
        update.mesh = mesh;
        update.sectionMaterials = DrawSectionMaterials;
        update.flags = renderer_test::PlainInstanceFlags;
        SceneChangeList changes;
        changes.meshUpdates = One(update);
        return radia.Apply(changes);
    }

    usize Captures() const noexcept {
        return radia.radia.SurfaceCache().Captures().Size();
    }

    Span<const DrawItemKey> Items() const noexcept {
        return radia.scene.IndirectDrawItems(0);
    }

    renderer_test::RadiaBench radia;
    renderer_test::BoxMesh coarse;
    render::RenderMeshSection sections[CoarseSections];
    renderer_test::SkinnedBoxMesh skinned;
    renderer_test::TestMaterial masked;
    renderer_test::TestMaterial translucent;
    renderer_test::TestMaterial textured;
    bool ready = false;
};

RenderInstanceIndirectMesh ToCoarse(uint32 index = 0) noexcept {
    return RenderInstanceIndirectMesh{InstanceId(index), CoarseMesh, CoarseMaterials, {}};
}

} // namespace

// 그리는 LOD를 바꿔도 다시 찍지 않는다. 간접 메시나 그 머티리얼이 바뀌면 다시 찍고, 묶음의 메시는
// 간접 메시다.
TEST(RenderIndirectMesh_CapturesTheIndirectMesh) {
    IndirectBench bench;
    render::GpuScene gpuScene(bench.radia.allocator, render::GpuSceneDesc{16, 2});
    REQUIRE(bench.ready && bench.radia.Add(InstanceAddOf(0, TranslationOf(0.0))));
    REQUIRE(gpuScene.Update(bench.radia.scene, bench.radia.meshes, bench.radia.frame));
    REQUIRE(bench.Captures() == 6 && bench.radia.Settle());

    // 간접 메시가 없으면 그리는 메시를 찍으므로 LOD가 바뀔 때 다시 찍는다.
    CHECK(bench.radia.scene.IndirectMesh(0) == BoxMeshId(0));
    REQUIRE(bench.Draw(BoxMeshId(1)));
    CHECK(bench.Captures() == 6 && bench.radia.scene.IndirectMesh(0) == BoxMeshId(1));
    REQUIRE(bench.radia.Settle());

    RenderInstanceIndirectMesh indirect = ToCoarse();
    REQUIRE(bench.SetIndirect(indirect));
    CHECK(bench.Captures() == 6 && bench.radia.scene.IndirectMesh(0) == CoarseMesh);
    CHECK(bench.radia.scene.Mesh(0) == BoxMeshId(1));
    render::RadiaCaptureDraws draws(bench.radia.allocator);
    REQUIRE(BuildRadiaCaptureDraws(bench.radia.radia, bench.radia.scene, gpuScene, nullptr,
                                   bench.radia.allocator, draws));
    // 반투명 section은 찍지 않는다.
    REQUIRE(draws.rows.Size() == 1 && draws.batches.Size() == 2);
    CHECK(draws.batches[0].mesh == CoarseMesh && draws.batches[1].mesh == CoarseMesh);
    CHECK(draws.batches[0].section + draws.batches[1].section == 2);
    REQUIRE(bench.radia.Settle());

    const uint64 stamp = bench.radia.scene.IndirectStamp(0);
    const uint64 drawnStamp = bench.radia.scene.MaterialStamp(0);
    REQUIRE(bench.Draw(BoxMeshId(0)));
    CHECK(bench.Captures() == 0 && bench.radia.scene.IndirectStamp(0) == stamp);
    CHECK(bench.radia.scene.MaterialStamp(0) > drawnStamp);
    CHECK(bench.radia.scene.IndirectMesh(0) == CoarseMesh);

    const RenderMaterialId others[CoarseSections] = {MaskedMaterial, DrawMaterialId,
                                                     DrawMaterialId};
    indirect.sectionMaterials = others;
    REQUIRE(bench.SetIndirect(indirect));
    CHECK(bench.Captures() == 6 && bench.Items().Size() == 6);
    REQUIRE(bench.radia.Settle());

    // 그리는 메시로 돌아간다. 두 번째에는 바뀐 것이 없다.
    indirect.mesh = {};
    REQUIRE(bench.SetIndirect(indirect));
    CHECK(bench.Captures() == 6 && bench.radia.scene.IndirectMesh(0) == BoxMeshId(0));
    REQUIRE(bench.radia.Settle());
    REQUIRE(bench.SetIndirect(indirect));
    CHECK(bench.Captures() == 0 && bench.radia.scene.ContractViolations() == 0);
}

// 깊이와 BasePass 항목만 만든다. 숨긴 section, 반투명 section은 빠지고 컬은 물체와 머티리얼의
// 것이다.
TEST(RenderIndirectMesh_ItemsFollowTheSections) {
    IndirectBench bench;
    REQUIRE(bench.ready && bench.radia.Add(InstanceAddOf(0, TranslationOf(0.0))));
    REQUIRE(bench.SetIndirect(ToCoarse()));
    REQUIRE(bench.Items().Size() == 4);
    CHECK(bench.Items()[0] ==
          (DrawItemKey{MeshPass::PositionDepth, CoarseMesh, graphics::CullMode::Back, {}, 0}));
    CHECK(bench.Items()[1] == (DrawItemKey{MeshPass::BasePass, CoarseMesh, graphics::CullMode::Back,
                                           DrawMaterialId, 0}));
    CHECK(bench.Items()[2] == (DrawItemKey{MeshPass::MaterialDepth, CoarseMesh,
                                           graphics::CullMode::None, MaskedMaterial, 2}));
    CHECK(bench.Items()[3] == (DrawItemKey{MeshPass::BasePass, CoarseMesh, graphics::CullMode::None,
                                           MaskedMaterial, 2}));

    // 뒤집힌 변환은 컬도 뒤집는다.
    REQUIRE(bench.radia.Move(0, Mat4d::Scale(Vec3d(-1.0, 1.0, 1.0))));
    REQUIRE(bench.Items().Size() == 4);
    CHECK(bench.Items()[1].cull == graphics::CullMode::Front &&
          bench.Items()[3].cull == graphics::CullMode::None);

    const uint8 firstHidden[CoarseSections] = {render::RenderSectionHidden, 0, 0};
    RenderInstanceIndirectMesh indirect = ToCoarse();
    indirect.sectionStates = firstHidden;
    REQUIRE(bench.SetIndirect(indirect));
    REQUIRE(bench.Items().Size() == 2);
    CHECK(bench.Items()[0].section == 2 && bench.Items()[1].section == 2);
}

// 기다리는 머티리얼이 준비되면 항목이 들어온다. 그 전에는 카드를 놓지 않는다.
TEST(RenderIndirectMesh_WaitsForItsMaterials) {
    IndirectBench bench;
    REQUIRE(bench.ready);
    bench.radia.materials.context.texture = render::RenderResourceState::Pending;
    REQUIRE(bench.radia.materials.table.Add(TexturedMaterial, bench.textured.Desc()));
    const RenderMaterialId waiting[CoarseSections] = {TexturedMaterial, DrawMaterialId,
                                                      DrawMaterialId};
    RenderInstanceIndirectMesh indirect = ToCoarse();
    indirect.sectionMaterials = waiting;
    const RenderInstanceAdd add = InstanceAddOf(0, TranslationOf(0.0));
    SceneChangeList changes;
    changes.adds = One(add);
    changes.indirectMeshes = One(indirect);
    REQUIRE(bench.radia.Apply(changes));
    const render::RenderScene& scene = bench.radia.scene;
    CHECK(!scene.HasWaitingSections(0) && scene.HasWaitingIndirectSections(0));
    CHECK(bench.Items().Size() == 4 && bench.radia.radia.PlacedCount() == 0);

    const uint64 stamp = scene.IndirectStamp(0);
    const uint64 drawnStamp = scene.MaterialStamp(0);
    bench.radia.materials.context.texture = render::RenderResourceState::Ready;
    bench.radia.materials.table.RefreshWaiting();
    REQUIRE(bench.radia.Apply());
    CHECK(!scene.HasWaitingIndirectSections(0) && bench.Items().Size() == 6);
    CHECK(scene.IndirectStamp(0) > stamp && scene.MaterialStamp(0) == drawnStamp);
    CHECK(bench.radia.radia.PlacedCount() == 1);
}

// voxel화도 간접 메시를 읽는다. 그리는 LOD만 바뀌면 다시 만들지 않고, 간접 메시만 바뀌어도 그 행을
// 다시 본다.
TEST(RenderIndirectMesh_VoxelRowsReadTheIndirectMesh) {
    IndirectBench bench;
    REQUIRE(bench.ready && bench.radia.Add(InstanceAddOf(0, TranslationOf(0.0))));
    REQUIRE(bench.SetIndirect(ToCoarse()));
    render::VoxelConeTracingSettings settings;
    settings.levels = 1;
    settings.pagesPerAxis = 4;
    settings.minVoxelSize = 10.0f;
    render::VoxelClipmap clipmap(bench.radia.allocator);
    render::VoxelRowTracker tracker(bench.radia.allocator);
    REQUIRE(clipmap.Configure(settings));
    const render::RenderScene& scene = bench.radia.scene;
    const render::RenderMaterialTable& materials = bench.radia.materials.table;
    const auto track = [&](render::VoxelRowPose& pose) noexcept {
        tracker.BeginFrame();
        pose = {};
        return render::MakeVoxelRowPose(scene, 0, &materials, pose) &&
               tracker.Track(0, &pose, clipmap).IsOk();
    };
    render::VoxelRowPose first;
    REQUIRE(track(first));
    CHECK(first.mesh == CoarseMesh);
    CHECK(!tracker.NeedsTrack(scene, 0, scene.LastFrame(), false));

    REQUIRE(bench.Draw(BoxMeshId(1)));
    render::VoxelRowPose swapped;
    REQUIRE(track(swapped));
    CHECK(swapped.mesh == first.mesh && swapped.sectionKey == first.sectionKey &&
          swapped.materialKey == first.materialKey);

    const RenderMaterialId others[CoarseSections] = {MaskedMaterial, TranslucentMaterial,
                                                     MaskedMaterial};
    RenderInstanceIndirectMesh indirect = ToCoarse();
    indirect.sectionMaterials = others;
    REQUIRE(bench.SetIndirect(indirect));
    CHECK(tracker.NeedsTrack(scene, 0, scene.LastFrame(), false));
    render::VoxelRowPose recolored;
    REQUIRE(track(recolored));
    CHECK(recolored.sectionKey != first.sectionKey);
    CHECK(!tracker.NeedsTrack(scene, 0, scene.LastFrame(), false));

    // 같은 값을 다시 보내면 한 번만 다시 보고, voxel을 새로 만들 까닭은 없다.
    REQUIRE(bench.SetIndirect(indirect));
    CHECK(tracker.NeedsTrack(scene, 0, scene.LastFrame(), false));
    render::VoxelRowPose repeated;
    REQUIRE(track(repeated));
    CHECK(repeated.sectionKey == recolored.sectionKey);
    CHECK(!tracker.NeedsTrack(scene, 0, scene.LastFrame(), false));
}

// 그리는 메시가 Polyte이면 간접 메시를 쓰지 않는다. 보통 메시로 바꾸면 그때부터 쓴다.
TEST(RenderIndirectMesh_PolyteIgnoresIt) {
    polyte_scene_test::PolyteSceneBench bench;
    const RenderMeshId OtherMesh = BoxMeshId(2);
    REQUIRE(bench.ready && bench.meshes.Add(OtherMesh, bench.mesh.desc).IsOk());
    const RenderInstanceAdd add = InstanceAddOf(0, TranslationOf(0.0));
    const RenderInstanceIndirectMesh indirect{InstanceId(0), OtherMesh, DrawSectionMaterials, {}};
    SceneChangeList added;
    added.adds = One(add);
    added.indirectMeshes = One(indirect);
    REQUIRE(bench.Apply(added));
    CHECK(bench.scene.IndirectMesh(0) == BoxMeshId());
    CHECK(bench.scene.IndirectDrawItems(0).Data() == bench.scene.DrawItems(0).Data());
    const uint64 stamp = bench.scene.IndirectStamp(0);

    // 쓰지 않는 간접 메시를 바꿔도 찍어 둔 것은 그대로다.
    SceneChangeList changes;
    changes.indirectMeshes = One(indirect);
    REQUIRE(bench.Apply(changes));
    CHECK(bench.scene.IndirectStamp(0) == stamp);

    RenderInstanceMeshUpdate update;
    update.id = InstanceId(0);
    update.mesh = BoxMeshId(1);
    update.sectionMaterials = DrawSectionMaterials;
    update.flags = renderer_test::PlainInstanceFlags;
    changes = {};
    changes.meshUpdates = One(update);
    REQUIRE(bench.Apply(changes));
    CHECK(bench.scene.IndirectMesh(0) == OtherMesh && bench.scene.IndirectStamp(0) > stamp);
    const uint64 plainStamp = bench.scene.IndirectStamp(0);

    update.mesh = BoxMeshId();
    REQUIRE(bench.Apply(changes));
    CHECK(bench.scene.IndirectMesh(0) == BoxMeshId() && bench.scene.IndirectStamp(0) > plainStamp);
}

// 맞지 않는 갱신은 그것만 버린다. 인스턴스와 앞의 간접 메시는 남는다.
TEST(RenderIndirectMesh_InvalidUpdatesAreIgnored) {
    IndirectBench bench;
    REQUIRE(bench.ready);
    RenderInstanceAdd skinned = InstanceAddOf(1, TranslationOf(500.0));
    skinned.desc.kind = render::RenderInstanceKind::SkinnedMesh;
    skinned.desc.mesh = SkinnedMesh;
    const RenderInstanceAdd adds[] = {InstanceAddOf(0, TranslationOf(0.0)), skinned};
    REQUIRE(bench.radia.Add(adds) && bench.SetIndirect(ToCoarse()));
    const render::RenderScene& scene = bench.radia.scene;
    const uint64 stamp = scene.IndirectStamp(0);
    uint64 violations = scene.ContractViolations();
    CHECK(violations == 0);

    const auto rejects = [&](const RenderInstanceIndirectMesh& update) noexcept {
        const bool applied = bench.SetIndirect(update);
        const bool isCounted = scene.ContractViolations() == violations + 1;
        violations = scene.ContractViolations();
        return applied && isCounted;
    };
    RenderInstanceIndirectMesh update = ToCoarse();
    update.id = InstanceId(0, 2);
    CHECK(rejects(update));
    update.id = InstanceId(40);
    CHECK(rejects(update));
    update = ToCoarse();
    update.mesh = MissingMesh;
    CHECK(rejects(update));
    update = ToCoarse();
    update.sectionMaterials = DrawSectionMaterials;
    CHECK(rejects(update));
    const uint8 shortStates[] = {0};
    update = ToCoarse();
    update.sectionStates = shortStates;
    CHECK(rejects(update));
    // 본이 있는 메시는 정적 인스턴스가 그릴 수 없다.
    update = ToCoarse();
    update.mesh = SkinnedMesh;
    update.sectionMaterials = DrawSectionMaterials;
    CHECK(rejects(update));
    update.id = InstanceId(1);
    CHECK(rejects(update));
    CHECK(rejects(ToCoarse(1)));

    CHECK(scene.LiveCount() == 2 && scene.IndirectMesh(0) == CoarseMesh);
    CHECK(scene.IndirectStamp(0) == stamp && bench.Items().Size() == 4);
    CHECK(scene.IndirectMesh(1) == SkinnedMesh);
    CHECK(bench.radia.meshes.UserCount(CoarseMesh) == 1);
}

// 메시와 머티리얼의 사용자를 센다. 인스턴스를 빼면 놓고, 같은 자리의 새 인스턴스에는 남지 않는다.
TEST(RenderIndirectMesh_ReleasesItsUsers) {
    IndirectBench bench;
    REQUIRE(bench.ready && bench.radia.Add(InstanceAddOf(0, TranslationOf(0.0))));
    render::RenderMeshTable& meshes = bench.radia.meshes;
    render::RenderMaterialTable& materials = bench.radia.materials.table;
    REQUIRE(bench.SetIndirect(ToCoarse()) && bench.SetIndirect(ToCoarse()));
    CHECK(meshes.UserCount(CoarseMesh) == 1 && materials.UserCount(MaskedMaterial) == 1 &&
          materials.UserCount(DrawMaterialId) == 2);
    CHECK(meshes.Remove(CoarseMesh).Error() == ErrorCode::Busy);

    const RenderInstanceId removed = InstanceId(0);
    RenderInstanceAdd again = InstanceAddOf(0, TranslationOf(0.0));
    again.id = InstanceId(0, 2);
    SceneChangeList changes;
    changes.removes = One(removed);
    changes.adds = One(again);
    REQUIRE(bench.radia.Apply(changes));
    CHECK(bench.radia.scene.IndirectMesh(0) == BoxMeshId());
    CHECK(meshes.UserCount(CoarseMesh) == 0 && materials.UserCount(MaskedMaterial) == 0 &&
          materials.UserCount(DrawMaterialId) == 1);
    CHECK(meshes.Remove(CoarseMesh).IsOk());
}

// 어느 할당이 실패해도 장면은 바뀌지 않고, 메모리가 돌아오면 같은 갱신이 된다.
TEST(RenderIndirectMesh_AllocationFailureKeepsTheScene) {
    IndirectBench bench;
    REQUIRE(bench.ready);
    render::RenderMeshTable& meshes = bench.radia.meshes;
    render::RenderMaterialTable& materials = bench.radia.materials.table;
    bool done = false;
    uint64 attempt = 1;
    for (; !done; ++attempt) {
        REQUIRE(attempt < 32);
        test::NFailAllocator failing(bench.radia.allocator);
        render::RenderScene scene(failing, renderer_test::RadiaTestSceneId);
        const RenderInstanceAdd add = InstanceAddOf(0, TranslationOf(0.0));
        SceneChangeList changes;
        changes.adds = One(add);
        REQUIRE(scene.ApplyInstanceChanges(changes, meshes, materials, 1));
        const RenderInstanceIndirectMesh indirect = ToCoarse();
        changes = {};
        changes.indirectMeshes = One(indirect);
        failing.FailOnAttempt(attempt);
        done = scene.ApplyInstanceChanges(changes, meshes, materials, 2).IsOk();
        failing.DisableFailure();
        if (!done) {
            CHECK(scene.IndirectMesh(0) == BoxMeshId() && meshes.UserCount(CoarseMesh) == 0);
            CHECK(materials.UserCount(MaskedMaterial) == 0);
            REQUIRE(scene.ApplyInstanceChanges(changes, meshes, materials, 2));
        }

        CHECK(scene.IndirectMesh(0) == CoarseMesh && scene.IndirectDrawItems(0).Size() == 4);
        scene.Clear(meshes, materials);
        CHECK(meshes.UserCount(CoarseMesh) == 0);
    }

    CHECK(attempt > 4);
}

} // namespace render_indirect_mesh_tests_file
