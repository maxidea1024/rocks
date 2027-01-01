#include "InstanceGroupBench.h"

#include <Base/InitializerList.h>
#include <MaterialSchema/MaterialTraitEnums.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/InstanceCullLists.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <TestSupport/Test.h>

// 인스턴스 묶음의 그리기 목록 시험이다(Docs/Design/Renderer 55.8절 시험 5·6, RSI2a): 음수 scale
// 나누기, 낱개 메시와 합치기, 후보 번호, 보이는 chunk, velocity, 상한에서 자르기, 투명.
using namespace rocks;

namespace instance_group_batch_tests_file {

using render::DrawRows;
using render::InstanceBatch;
using render::MeshPass;
using render::RenderInstanceAdd;
using render::RenderInstanceTransform;
using render::SceneChangeList;
using render::VisibleInstanceChunk;
using render::VisibleInstanceGroup;
using render::VisibleInstances;
using renderer_test::GroupBench;
using renderer_test::GroupId;
using renderer_test::GroupLocal;
using renderer_test::GroupLocalAt;
using renderer_test::GroupUpdate;
using renderer_test::GroupValues;

// 행 0은 자리 70개인 묶음이고 자리 0, 2, 3, 69에 인스턴스가 있다. 자리 2는 뒤집혔다. 행 1은 같은
// 메시의 낱개 인스턴스다.
struct BatchScene : GroupBench {
    explicit BatchScene(uint32 maxRows = 4096, uint32 growthRows = 4096) noexcept
        : GroupBench(maxRows, growthRows), indices(allocator), candidates(allocator),
          batches(allocator) {
    }

    bool Fill(Span<const render::RenderMaterialId> materialIds,
              render::RenderOcclusionTest test = render::RenderOcclusionTest::Automatic) noexcept {
        GroupUpdate update(allocator, GroupId(0), GroupValues(70));
        update.Spawn(0, GroupLocalAt(0.0, 0.0, 0.0));
        update.Spawn(2, GroupLocal(Mat4d::Scale(Vec3d(-1.0, 1.0, 1.0))));
        update.Spawn(3, GroupLocalAt(300.0, 0.0, 0.0));
        update.Spawn(69, GroupLocalAt(6900.0, 0.0, 0.0));
        RenderInstanceAdd adds[] = {
            {GroupId(0), Desc(Mat4d::Identity())},
            {GroupId(1), Desc(Mat4d::Identity(), render::RenderInstanceKind::StaticMesh)}};
        adds[0].desc.sectionMaterials = materialIds;
        adds[1].desc.sectionMaterials = materialIds;
        adds[0].desc.occlusionTest = test;
        adds[1].desc.occlusionTest = test;
        SceneChangeList changes;
        changes.adds = adds;
        changes.instanceGroupUpdates =
            Span<const render::RenderInstanceGroupUpdate>(&update.View(), 1);
        return Apply(changes);
    }

    // rows의 pass 묶음을 새로 만든다. 성공 값은 그리지 못한 인스턴스 수다.
    Result<uint32> Build(const DrawRows& rows, MeshPass pass, bool movingOnly = false,
                         usize maxIndices = 1024) noexcept {
        indices.Clear();
        candidates.Clear();
        batches.Clear();
        return render::AppendInstanceBatches(scene, gpu, rows, pass, maxIndices, allocator, indices,
                                             batches, movingOnly, &candidates);
    }

    // 묶음 자리의 GPU 행이다.
    uint32 SlotGpuRow(uint32 slot) const noexcept {
        return gpu.GroupRowsOf(0).first + slot;
    }

    bool Is(usize index, uint32 gpuRow, uint32 candidate) const noexcept {
        return index < indices.Size() && indices[index] == gpuRow && candidates[index] == candidate;
    }

    // 목록의 모든 후보 번호가 후보 목록에서 같은 GPU 행을 가리키는가다.
    bool CandidatesMatch(const DrawRows& rows) noexcept {
        Array<uint32> culled(allocator);
        if (!culled.TryResize(render::CountCandidates(scene, rows))) {
            return false;
        }

        render::FillInstanceCullCandidates(scene, gpu, rows, culled.View());
        bool match = indices.Size() == candidates.Size();
        for (usize index = 0; index < indices.Size() && match; ++index) {
            const uint32 candidate = candidates[index] & render::InstanceCandidateIndexMask;
            match = candidate < culled.Size() &&
                    (culled[candidate] & ~render::InstanceCullAlwaysVisibleBit) == indices[index];
        }

        return match;
    }

    Array<uint32> indices;
    Array<uint32> candidates;
    Array<InstanceBatch> batches;
};

constexpr uint32 Rows[] = {0, 1};

TEST(InstanceGroupBatch_SplitsMirroredSlots) {
    BatchScene bench;
    REQUIRE(bench.ready && bench.Fill(renderer_test::DrawSectionMaterials));
    auto undrawn = bench.Build(Rows, MeshPass::PositionDepth);
    REQUIRE(undrawn && undrawn.Value() == 0);
    // 뒤집히지 않은 자리와 낱개 메시가 한 묶음이고, 뒤집힌 자리는 반대 컬 방향의 묶음이다.
    REQUIRE(bench.batches.Size() == 2 && bench.indices.Size() == 5);
    CHECK(bench.batches[0].cull == graphics::CullMode::Back && bench.batches[0].count == 4);
    CHECK(bench.batches[1].cull == graphics::CullMode::Front && bench.batches[1].count == 1);
    CHECK(bench.batches[1].offset == 4);
    // 후보 번호는 묶음의 점유한 자리 순번이고, 낱개 행은 그다음 번호다.
    CHECK(bench.Is(0, bench.SlotGpuRow(0), 0) && bench.Is(1, bench.SlotGpuRow(3), 2));
    CHECK(bench.Is(2, bench.SlotGpuRow(69), 3) && bench.Is(3, bench.gpu.GpuRowOf(1), 4));
    CHECK(bench.Is(4, bench.SlotGpuRow(2), 1));
    CHECK(render::CountCandidates(bench.scene, Rows) == 5 && bench.CandidatesMatch(Rows));

    // primitive를 뒤집으면 묶음의 두 쪽이 바뀐다.
    const RenderInstanceTransform mirrored{GroupId(0), Mat4d::Scale(Vec3d(1.0, -1.0, 1.0)), Vec3d(),
                                           true};
    SceneChangeList changes;
    changes.transforms = Span<const RenderInstanceTransform>(&mirrored, 1);
    REQUIRE(bench.Apply(changes));
    REQUIRE(bench.Build(Rows, MeshPass::PositionDepth) && bench.batches.Size() == 2);
    CHECK(bench.batches[0].cull == graphics::CullMode::Back && bench.batches[0].count == 2);
    CHECK(bench.Is(0, bench.SlotGpuRow(2), 1) && bench.Is(1, bench.gpu.GpuRowOf(1), 4));
    CHECK(bench.batches[1].count == 3 && bench.CandidatesMatch(Rows));
}

// 보이는 chunk만 그린다. 후보 번호도 보이는 인스턴스에서만 센다.
TEST(InstanceGroupBatch_DrawsTheVisibleChunks) {
    BatchScene bench;
    REQUIRE(bench.ready && bench.Fill(renderer_test::DrawSectionMaterials));
    VisibleInstances visible(bench.allocator);
    REQUIRE(visible.groups.TryPushBack(VisibleInstanceGroup{0, 0, 1, 1}));
    REQUIRE(visible.chunks.TryPushBack(VisibleInstanceChunk{1, 0}));
    const DrawRows rows(Rows, &visible);
    REQUIRE(bench.Build(rows, MeshPass::PositionDepth) && bench.batches.Size() == 1);
    REQUIRE(bench.indices.Size() == 2);
    CHECK(bench.Is(0, bench.SlotGpuRow(69), 0) && bench.Is(1, bench.gpu.GpuRowOf(1), 1));
    CHECK(bench.CandidatesMatch(rows));

    // 보이는 chunk가 없는 묶음은 후보도 없다.
    visible.groups[0] = VisibleInstanceGroup{0, 0, 0, 0};
    REQUIRE(bench.Build(rows, MeshPass::PositionDepth));
    REQUIRE(bench.indices.Size() == 1);
    CHECK(bench.Is(0, bench.gpu.GpuRowOf(1), 0) && bench.CandidatesMatch(rows));
}

// velocity는 움직인 자리만, primitive가 움직이면 모든 자리다. 후보 번호는 depth와 같다.
TEST(InstanceGroupBatch_VelocityTakesMovingSlots) {
    BatchScene bench;
    REQUIRE(bench.ready && bench.Fill(renderer_test::DrawSectionMaterials));
    REQUIRE(bench.Build(Rows, MeshPass::Velocity, true));
    CHECK(bench.batches.IsEmpty());

    GroupUpdate moved(bench.allocator, GroupId(0), GroupValues(70));
    moved.Place(3, GroupLocalAt(301.0, 0.0, 0.0));
    REQUIRE(bench.ApplyUpdate(moved.View()));
    CHECK(bench.scene.InstanceGroup(0)->MovingMask(0) == uint64{1} << 3);
    CHECK(bench.scene.InstanceGroup(0)->MovingMask(1) == 0);
    CHECK(render::HasInstanceVelocity(bench.scene, 0));
    CHECK(!render::EveryInstanceHasVelocity(bench.scene, 0));
    REQUIRE(bench.Build(Rows, MeshPass::Velocity, true));
    REQUIRE(bench.indices.Size() == 1);
    CHECK(bench.Is(0, bench.SlotGpuRow(3), 2) && bench.CandidatesMatch(Rows));

    const RenderInstanceTransform transform{GroupId(0), Mat4d::Translation(Vec3d(5.0, 0.0, 0.0)),
                                            Vec3d(), false};
    SceneChangeList changes;
    changes.transforms = Span<const RenderInstanceTransform>(&transform, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(render::EveryInstanceHasVelocity(bench.scene, 0));
    REQUIRE(bench.Build(Rows, MeshPass::Velocity, true));
    CHECK(bench.indices.Size() == 4 && bench.CandidatesMatch(Rows));

    // 멈춘 다음 프레임에는 없다.
    REQUIRE(bench.Apply(SceneChangeList{}));
    REQUIRE(bench.Build(Rows, MeshPass::Velocity, true));
    CHECK(bench.indices.IsEmpty());
}

// 꽉 찬 chunk와 빈자리가 있는 chunk가 이어져도 자리 순으로 모두 적고, 상한이 꽉 찬 chunk의 가운데에
// 걸리면 거기서 멈춘다.
TEST(InstanceGroupBatch_WritesFullAndPartialChunks) {
    constexpr uint32 SlotCount = 140;
    constexpr uint32 Hole = 70;
    BatchScene bench;
    REQUIRE(bench.ready);
    GroupUpdate update(bench.allocator, GroupId(0), GroupValues(SlotCount));
    for (uint32 slot = 0; slot < SlotCount; ++slot) {
        if (slot != Hole) {
            update.Spawn(slot, GroupLocalAt(100.0 * slot, 0.0, 0.0));
        }
    }

    RenderInstanceAdd add{GroupId(0), bench.Desc(Mat4d::Identity())};
    add.desc.sectionMaterials = renderer_test::DrawSectionMaterials;
    SceneChangeList changes;
    changes.adds = Span<const RenderInstanceAdd>(&add, 1);
    changes.instanceGroupUpdates = Span<const render::RenderInstanceGroupUpdate>(&update.View(), 1);
    REQUIRE(bench.Apply(changes));

    constexpr uint32 GroupRow[] = {0};
    auto undrawn = bench.Build(GroupRow, MeshPass::PositionDepth);
    REQUIRE(undrawn && undrawn.Value() == 0 && bench.indices.Size() == SlotCount - 1);
    for (uint32 index = 0; index < SlotCount - 1; ++index) {
        CHECK(bench.Is(index, bench.SlotGpuRow(index < Hole ? index : index + 1), index));
    }

    CHECK(bench.CandidatesMatch(GroupRow));

    constexpr uint32 Limit = 40;
    undrawn = bench.Build(GroupRow, MeshPass::PositionDepth, false, Limit);
    REQUIRE(undrawn && undrawn.Value() == SlotCount - 1 - Limit);
    REQUIRE(bench.indices.Size() == Limit && bench.candidates.Size() == Limit);
    CHECK(bench.Is(Limit - 1, bench.SlotGpuRow(Limit - 1), Limit - 1));
}

// 상한을 넘으면 들어가는 데까지 그리고 나머지 수를 돌려준다.
TEST(InstanceGroupBatch_CutsAtTheIndexLimit) {
    BatchScene bench;
    REQUIRE(bench.ready && bench.Fill(renderer_test::DrawSectionMaterials));
    auto undrawn = bench.Build(Rows, MeshPass::PositionDepth, false, 3);
    REQUIRE(undrawn && undrawn.Value() == 2);
    REQUIRE(bench.batches.Size() == 1 && bench.batches[0].count == 3);
    CHECK(bench.indices.Size() == 3 && bench.CandidatesMatch(Rows));
}

// 자라는 묶음은 버퍼가 늘 때까지 가진 행만 그린다. 후보 번호는 어긋나지 않는다.
TEST(InstanceGroupBatch_WaitingSlotsAreNotDrawn) {
    BatchScene bench(100000, 128);
    REQUIRE(bench.ready && bench.Fill(renderer_test::DrawSectionMaterials));
    REQUIRE(bench.Apply(SceneChangeList{}) && bench.Apply(SceneChangeList{}));
    REQUIRE(bench.gpu.HasAllRows(bench.scene, 0) && bench.gpu.HasAllRows(bench.scene, 1));
    GroupUpdate grow(bench.allocator, GroupId(0), GroupValues(1000));
    grow.Spawn(999, GroupLocalAt(99900.0, 0.0, 0.0));
    REQUIRE(bench.ApplyUpdate(grow.View()));
    REQUIRE(bench.gpu.GroupRowsOf(0).count < 1000);
    CHECK(!bench.gpu.HasAllRows(bench.scene, 0) && bench.gpu.HasAllRows(bench.scene, 1));
    REQUIRE(bench.Build(Rows, MeshPass::PositionDepth));
    CHECK(bench.indices.Size() == 5 && bench.CandidatesMatch(Rows));
    CHECK(render::CountCandidates(bench.scene, Rows) == 6);

    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(bench.gpu.HasAllRows(bench.scene, 0));
    REQUIRE(bench.Build(Rows, MeshPass::PositionDepth));
    CHECK(bench.indices.Size() == 6 && bench.CandidatesMatch(Rows));
}

// 투명은 묶음 하나가 정렬 단위다. 뒤집힌 자리는 바로 뒤의 그리기다.
TEST(InstanceGroupBatch_TranslucentGroupSortsAsOne) {
    // 머티리얼 테이블은 desc의 배열을 가리키기만 한다.
    SystemAllocator allocator;
    renderer_test::TestMaterialOptions options;
    options.blendMode = BlendMode::Translucent;
    const renderer_test::TestMaterial glass(allocator, options);
    BatchScene bench;
    REQUIRE(bench.ready);
    const render::RenderMaterialId glassId{SlotHandle{1, 1}};
    REQUIRE(glass.ready && bench.materials.table.Add(glassId, glass.Desc()));
    REQUIRE(bench.Fill(Span<const render::RenderMaterialId>(&glassId, 1)));
    // 묶음의 합친 경계 중심은 X 3451 근처, 낱개는 X 1이다. 카메라에서 먼 쪽이 먼저다.
    const auto build = [&bench](const Vec3d& camera) noexcept {
        bench.indices.Clear();
        bench.candidates.Clear();
        bench.batches.Clear();
        return render::AppendTranslucentBatches(bench.scene, bench.gpu, Rows, MeshPass::Translucent,
                                                camera, 1024, bench.allocator, bench.indices,
                                                bench.batches, &bench.candidates)
            .IsOk();
    };
    REQUIRE(build(Vec3d()) && bench.batches.Size() == 3 && bench.indices.Size() == 5);
    CHECK(bench.batches[0].count == 3 && bench.batches[0].cull == graphics::CullMode::Back);
    CHECK(bench.batches[1].count == 1 && bench.batches[1].cull == graphics::CullMode::Front);
    CHECK(bench.batches[2].count == 1 && bench.indices[4] == bench.gpu.GpuRowOf(1));
    CHECK(bench.indices[0] == bench.SlotGpuRow(0) && bench.indices[3] == bench.SlotGpuRow(2));
    REQUIRE(build(Vec3d(4000.0, 0.0, 0.0)) && bench.batches.Size() == 3);
    CHECK(bench.indices[0] == bench.gpu.GpuRowOf(1) && bench.batches[1].count == 3);
}

// 반투명 묶음의 후보 번호와 소속이다(27.10절). 번호는 판정 후보 목록과 같고, 목록에 없는 행과
// 깊이를 보지 않는 머티리얼은 표지 없이 뽑는다.
TEST(InstanceGroupBatch_TranslucentCandidates) {
    constexpr uint32 Final = render::InstanceCandidateFinalGroup;
    constexpr uint32 Always = Final | render::InstanceCandidateAlwaysSelected;
    using material::TranslucencyPass;
    using render::RenderOcclusionTest;
    struct Case {
        TranslucencyPass translucencyPass;
        RenderOcclusionTest test;
        uint32 group;
    };

    const Case cases[] = {
        {TranslucencyPass::AfterDepthOfField, RenderOcclusionTest::Automatic, Final},
        {TranslucencyPass::BeforeDepthOfField, RenderOcclusionTest::Automatic, Final},
        {TranslucencyPass::AfterMotionBlur, RenderOcclusionTest::Automatic, Always},
        {TranslucencyPass::AfterMotionBlur, RenderOcclusionTest::Never, Always},
        {TranslucencyPass::AfterMotionBlur, RenderOcclusionTest::Always, Final}};
    for (const Case& test : cases) {
        SystemAllocator allocator;
        renderer_test::TestMaterialOptions options;
        options.blendMode = BlendMode::Translucent;
        options.translucencyPass = test.translucencyPass;
        const renderer_test::TestMaterial glass(allocator, options);
        BatchScene bench;
        REQUIRE(bench.ready);
        const render::RenderMaterialId glassId{SlotHandle{1, 1}};
        REQUIRE(glass.ready && bench.materials.table.Add(glassId, glass.Desc()));
        REQUIRE(bench.Fill(Span<const render::RenderMaterialId>(&glassId, 1), test.test));
        const auto build = [&bench](const DrawRows* candidateRows) noexcept {
            bench.indices.Clear();
            bench.candidates.Clear();
            bench.batches.Clear();
            return render::AppendTranslucentBatches(
                       bench.scene, bench.gpu, Rows, MeshPass::Translucent, Vec3d(), 1024,
                       bench.allocator, bench.indices, bench.batches, &bench.candidates, 0, nullptr,
                       false, {},
                       render::TranslucentCullInputs{candidateRows, &bench.materials.table})
                .IsOk();
        };
        // 묶음의 뒤집히지 않은 자리 0, 3, 69, 뒤집힌 자리 2, 낱개 행의 순서다.
        const DrawRows all(Rows);
        REQUIRE(build(&all) && bench.indices.Size() == 5);
        CHECK(bench.Is(0, bench.SlotGpuRow(0), 0u | test.group));
        CHECK(bench.Is(1, bench.SlotGpuRow(3), 2u | test.group));
        CHECK(bench.Is(2, bench.SlotGpuRow(69), 3u | test.group));
        CHECK(bench.Is(3, bench.SlotGpuRow(2), 1u | test.group));
        CHECK(bench.Is(4, bench.gpu.GpuRowOf(1), 4u | test.group));
        CHECK(bench.CandidatesMatch(all));

        // 앞 행이 후보에서 빠지면(Polyte 행처럼) 뒤 행의 번호가 당겨진다.
        const uint32 last[] = {1};
        const DrawRows onlyLast(last);
        REQUIRE(build(&onlyLast) && bench.indices.Size() == 5);
        for (usize index = 0; index < 4; ++index) {
            CHECK((bench.candidates[index] & ~render::InstanceCandidateIndexMask) == Always);
        }

        CHECK(bench.Is(4, bench.gpu.GpuRowOf(1), 0u | test.group));

        // 뒤 행이 빠진다.
        const uint32 first[] = {0};
        const DrawRows onlyFirst(first);
        REQUIRE(build(&onlyFirst) && bench.indices.Size() == 5);
        CHECK(bench.Is(3, bench.SlotGpuRow(2), 1u | test.group));
        CHECK((bench.candidates[4] & ~render::InstanceCandidateIndexMask) == Always);
    }
}

namespace {

// pass가 묶음을 그리는 길이다(55.5절 테이블).
enum class GroupPassPath : uint8 {
    // 자기 항목을 보이는 chunk 목록으로 묶는다(AppendInstanceBatches).
    Chunks,
    // 자기 항목을 거리로 정렬한다. 묶음 하나가 정렬 단위다(AppendTranslucentBatches).
    Sorted,
    // 항목이 없다. 다른 pass의 항목이나 묶음을 다시 그린다.
    Borrowed
};

// 새 MeshPass를 더하면 여기서 컴파일되지 않는다. 묶음을 어떻게 그릴지 정하고 적는다.
GroupPassPath PathOf(MeshPass pass) noexcept {
    switch (pass) {
    case MeshPass::PositionDepth:
    case MeshPass::MaterialDepth:
    case MeshPass::Velocity:
    case MeshPass::BasePass:
    case MeshPass::ShadowDepth:
    case MeshPass::ShadowMaterial:
    case MeshPass::Wireframe:
    case MeshPass::VolumetricFogVoxelize:
    case MeshPass::HitProxy:
    case MeshPass::HitProxyTranslucent:
    case MeshPass::CustomDepth:
    case MeshPass::Sky:
    case MeshPass::MaterialVelocity:
    case MeshPass::MotionVectorOffset:
        return GroupPassPath::Chunks;
    case MeshPass::Translucent:
    case MeshPass::Distortion:
    case MeshPass::SingleLayerWater:
    case MeshPass::TranslucentVelocity:
    case MeshPass::RadiaFrontLayer:
        return GroupPassPath::Sorted;
    // BasePass의 항목이다.
    case MeshPass::VoxelMaterial:
    case MeshPass::RadiaCardCapture:
    case MeshPass::LightmapDensity:
    // HitProxy의 항목이다.
    case MeshPass::EditorSelection:
    // Translucent의 묶음이다.
    case MeshPass::TranslucencyVolumeMark:
    case MeshPass::TranslucentShadowDepth:
    // 페이지마다 따로 고른다(RuntimeVirtualTextureDrawsTests가 시험한다).
    case MeshPass::RuntimeVirtualTexture:
    // 그림자 항목을 페이지 단계마다 고른다(VirtualShadowMeshDrawsTests가 시험한다).
    case MeshPass::VirtualShadowDepth:
    case MeshPass::VirtualShadowMaterial:
        return GroupPassPath::Borrowed;
    }

    return GroupPassPath::Borrowed;
}

} // namespace

// 모든 mesh pass가 묶음의 살아 있는 인스턴스를 빠짐없이 그린다.
TEST(InstanceGroupBatch_EveryPassDrawsEveryInstance) {
    constexpr uint32 LiveSlots = 4;
    renderer_test::TestMaterialOptions options[7];
    // 0은 보통 불투명이고, 나머지는 자기 pass를 갖는 머티리얼이다.
    options[1].blendMode = BlendMode::Masked;
    options[1].usesOpacityMask = true;
    options[2].usesMotionVectorOffset = true;
    options[3].blendMode = BlendMode::Translucent;
    options[3].usesDistortion = true;
    options[3].writesVelocity = true;
    options[3].frontLayerTranslucency = true;
    // 앞층 반사 pass는 빛을 받는 shading model만 그린다.
    options[3].shadingModels = 1u << static_cast<uint32>(ShadingModel::DefaultLit);
    options[4].shadingModels = 1u << static_cast<uint32>(ShadingModel::SingleLayerWater);
    options[5].isSky = true;
    options[6].domain = MaterialDomain::Volume;
    options[6].blendMode = BlendMode::Additive;

    bool drawn[render::MeshPassCount] = {};
    for (const renderer_test::TestMaterialOptions& option : options) {
        SystemAllocator allocator;
        const renderer_test::TestMaterial material(allocator, option);
        BatchScene bench;
        REQUIRE(bench.ready && material.ready);
        const render::RenderMaterialId id{SlotHandle{1, 1}};
        REQUIRE(bench.materials.table.Add(id, material.Desc()));

        GroupUpdate update(bench.allocator, GroupId(0), GroupValues(70));
        update.Spawn(0, GroupLocalAt(0.0, 0.0, 0.0));
        update.Spawn(2, GroupLocal(Mat4d::Scale(Vec3d(-1.0, 1.0, 1.0))));
        update.Spawn(3, GroupLocalAt(300.0, 0.0, 0.0));
        update.Spawn(69, GroupLocalAt(6900.0, 0.0, 0.0));
        RenderInstanceAdd add{GroupId(0), bench.Desc(Mat4d::Identity())};
        add.desc.sectionMaterials = Span<const render::RenderMaterialId>(&id, 1);
        add.desc.customDepth.enabled = true;
        SceneChangeList changes;
        changes.adds = Span<const RenderInstanceAdd>(&add, 1);
        changes.instanceGroupUpdates =
            Span<const render::RenderInstanceGroupUpdate>(&update.View(), 1);
        REQUIRE(bench.Apply(changes));

        bool hasItems[render::MeshPassCount] = {};
        for (const render::DrawItemKey& item : bench.scene.DrawItems(0)) {
            hasItems[static_cast<usize>(item.pass)] = true;
        }

        const uint32 rows[] = {0};
        for (usize index = 0; index < render::MeshPassCount; ++index) {
            const MeshPass pass = static_cast<MeshPass>(index);
            const GroupPassPath path = PathOf(pass);
            if (!hasItems[index]) {
                continue;
            }

            CHECK(path != GroupPassPath::Borrowed);
            drawn[index] = true;
            bench.indices.Clear();
            bench.candidates.Clear();
            bench.batches.Clear();
            auto undrawn =
                path == GroupPassPath::Sorted
                    ? render::AppendTranslucentBatches(bench.scene, bench.gpu, rows, pass, Vec3d(),
                                                       1024, bench.allocator, bench.indices,
                                                       bench.batches, &bench.candidates)
                    : bench.Build(rows, pass);
            REQUIRE(undrawn && undrawn.Value() == 0);
            // 뒤집힌 자리도 센다. 같은 자리가 두 번 나오지 않는다.
            CHECK(bench.indices.Size() == LiveSlots);
            for (const uint32 slot : {0u, 2u, 3u, 69u}) {
                uint32 found = 0;
                for (const uint32 gpuRow : bench.indices) {
                    found += gpuRow == bench.SlotGpuRow(slot) ? 1u : 0u;
                }

                CHECK(found == 1);
            }
        }
    }

    // 위 머티리얼들이 항목을 갖는 모든 pass를 지났다.
    for (usize index = 0; index < render::MeshPassCount; ++index) {
        CHECK(drawn[index] == (PathOf(static_cast<MeshPass>(index)) != GroupPassPath::Borrowed));
    }
}

} // namespace instance_group_batch_tests_file
