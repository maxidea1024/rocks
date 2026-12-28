#include "InstanceGroupBench.h"
#include "RendererTestMaterials.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/VoxelClusters.h>
#include <TestSupport/Test.h>

// 페이지와 겹치는 삼각형 묶음 고르기 시험이다(Docs/Design/Renderer 36.7.2절 VC8b): 겹치는 묶음을
// 하나도 빠뜨리지 않음, slice 계획이 slice마다 필요한 구간만 그림, 묶음이 없는 메시는 인스턴스로
// 묶음, 메시 표의 묶음 계약.
using namespace rocks;

namespace voxel_clusters_tests_file {

using render::InstanceBatch;
using render::RenderMeshCluster;
using render::RenderMeshId;
using render::RenderMeshSection;

constexpr uint32 ClusterIndices = render::RenderMeshClusterTriangles * 3;
// 첫 section은 묶음 70개(무리 셋 — 마지막 묶음은 삼각형 하나), 둘째는 묶음 하나다.
constexpr uint32 FirstClusters = 70;
constexpr uint32 FirstIndices = (FirstClusters - 1) * ClusterIndices + 3;
constexpr uint32 SecondIndices = 30;
// 묶음 상자 한 변(cm)과 간격이다. x로 줄지어 놓는다.
constexpr float BoxSize = 8.0f;
constexpr float BoxStep = 10.0f;

render::VoxelConeTracingSettings Settings() noexcept {
    render::VoxelConeTracingSettings settings;
    settings.levels = 2;
    settings.pagesPerAxis = 4;
    settings.minVoxelSize = 10.0f;
    return settings;
}

struct ClusterMesh {
    ClusterMesh() noexcept {
        stream.buffer = render::RenderBufferRef{SlotHandle{0, 1}};
        stream.stride = 12;
        sections[0] = RenderMeshSection{0, FirstIndices};
        sections[1] = RenderMeshSection{FirstIndices, SecondIndices};
        for (uint32 index = 0; index <= FirstClusters; ++index) {
            const float x = static_cast<float>(index) * BoxStep;
            clusters[index].min = Vec3(x, 0.0f, 0.0f);
            clusters[index].max = Vec3(x + BoxSize, BoxSize, BoxSize);
        }

        desc.streams = Span<const render::RenderVertexStreamDesc>(&stream, 1);
        desc.indices.buffer = render::RenderBufferRef{SlotHandle{1, 1}};
        desc.sections = sections;
        desc.clusters = clusters;
        const double half = FirstClusters * BoxStep * 0.5 + BoxStep;
        desc.bounds.center = Vec3d(half, 4.0, 4.0);
        desc.bounds.extent = Vec3d(half, 4.0, 4.0);
        desc.bounds.sphereRadius = half + 8.0;
    }

    render::RenderVertexStreamDesc stream;
    RenderMeshSection sections[2];
    RenderMeshCluster clusters[FirstClusters + 1];
    render::RenderMeshDesc desc;
};

RenderMeshId MeshId(uint32 index) noexcept {
    return RenderMeshId{SlotHandle{index, 1}};
}

// 메시 0은 묶음이 있고 메시 1은 같은 메시에 묶음만 없다.
struct Bench {
    Bench() noexcept
        : meshes(allocator), materials(allocator), scene(allocator, render::RenderSceneId{9, 1, 0}),
          plan(allocator) {
        ready = meshes.Add(MeshId(0), mesh.desc).IsOk();
        render::RenderMeshDesc plain = mesh.desc;
        plain.clusters = {};
        ready = ready && meshes.Add(MeshId(1), plain).IsOk();
    }

    ~Bench() {
        scene.Clear(meshes, materials);
    }

    // 행 row에 mesh를 offset으로 옮겨 놓는다.
    bool Add(uint32 row, uint32 meshIndex, const Vec3d& offset) noexcept {
        render::RenderInstanceDesc desc;
        desc.mesh = MeshId(meshIndex);
        desc.localToWorld = Mat4d::Translation(offset);
        desc.actorWorldPosition = offset;
        const render::RenderMaterialId both[] = {renderer_test::DrawSectionMaterials[0],
                                                 renderer_test::DrawSectionMaterials[0]};
        desc.sectionMaterials = both;
        const render::RenderInstanceAdd add{render::RenderInstanceId{SlotHandle{row, 1}}, desc};
        render::SceneChangeList changes;
        changes.adds = Span<const render::RenderInstanceAdd>(&add, 1);
        return scene.ApplyInstanceChanges(changes, meshes, materials, ++frame).IsOk();
    }

    SystemAllocator allocator;
    ClusterMesh mesh;
    render::RenderMeshTable meshes;
    renderer_test::ReadyMaterials materials;
    render::RenderScene scene;
    render::VoxelSlicePlan plan;
    uint64 frame = 0;
    bool ready = false;
};

InstanceBatch Batch(uint32 mesh, uint32 section, uint32 offset, uint32 count) noexcept {
    InstanceBatch batch;
    batch.pass = render::MeshPass::BasePass;
    batch.mesh = MeshId(mesh);
    batch.section = section;
    batch.offset = offset;
    batch.count = count;
    return batch;
}

// 상자 꼭짓점과 안쪽 점을 옮겨 brick 안에 드는 점이 있으면 그 묶음과 slice가 결과에 있어야 한다.
TEST(VoxelClusters_FindsEveryOverlap) {
    Bench bench;
    REQUIRE(bench.ready);
    const render::RenderMesh* mesh = bench.meshes.Find(MeshId(0));
    REQUIRE(mesh != nullptr && mesh->clusterGroups.Size() == 4);
    const render::VoxelConeTracingSettings settings = Settings();
    Array<render::VoxelClusterHit> hits(bench.allocator);
    uint32 inside = 0;
    uint32 missed = 0;
    usize selected = 0;
    for (const double yaw : {0.0, 30.0, 137.0}) {
        const Mat4d localToWorld = Mat4d::Scale(Vec3d(1.0, -2.0, 1.5)) *
                                   MakeRotation(Rotator<double>(25.0, yaw, 10.0).ToQuaternion()) *
                                   Mat4d::Translation(Vec3d(5.0, -30.0, 12.0));
        for (int32 x = -4; x < 4; ++x) {
            for (int32 y = -3; y < 3; ++y) {
                const render::VoxelLocalToVoxel toVoxel =
                    render::ComputeVoxelLocalToVoxel(settings, 0, IntVec3(x, y, 0), localToWorld);
                REQUIRE(render::FindVoxelClusters(*mesh, 0, toVoxel, hits));
                selected += hits.Size();
                for (uint32 cluster = 0; cluster < FirstClusters; ++cluster) {
                    const RenderMeshCluster& box = bench.mesh.clusters[cluster];
                    for (uint32 sample = 0; sample < 27; ++sample) {
                        const float u = static_cast<float>(sample % 3) * 0.5f;
                        const float v = static_cast<float>(sample / 3 % 3) * 0.5f;
                        const float w = static_cast<float>(sample / 9) * 0.5f;
                        const Vec4d local(math::Lerp(box.min.x, box.max.x, u),
                                          math::Lerp(box.min.y, box.max.y, v),
                                          math::Lerp(box.min.z, box.max.z, w), 1.0);
                        double voxel[3];
                        bool in = true;
                        for (uint32 axis = 0; axis < 3; ++axis) {
                            voxel[axis] = Dot(toVoxel.rows[axis], local);
                            in = in && voxel[axis] >= 0.0 && voxel[axis] < 16.0;
                        }

                        if (!in) {
                            continue;
                        }

                        ++inside;
                        bool found = false;
                        for (const render::VoxelClusterHit& hit : hits) {
                            bool covers = hit.cluster == cluster;
                            for (uint32 axis = 0; axis < 3; ++axis) {
                                const uint8 slice = static_cast<uint8>(voxel[axis]);
                                covers = covers && slice >= hit.slices.first[axis] &&
                                         slice <= hit.slices.last[axis];
                            }

                            found = found || covers;
                        }

                        missed += found ? 0u : 1u;
                    }
                }
            }
        }
    }

    CHECK(inside > 1000 && missed == 0);
    // 고른 수는 전체(페이지마다 모든 묶음)보다 훨씬 적다.
    CHECK(selected * 10 < usize{3} * 48 * FirstClusters);
}

// 줄지은 묶음 메시: x축 slice마다 그 층에 걸친 묶음 구간만, 이어진 묶음은 구간 하나다. 마지막
// 묶음의 구간은 section 끝에서 끊긴다.
TEST(VoxelClusters_SlicePlanDrawsOverlappingRanges) {
    Bench bench;
    REQUIRE(bench.ready && bench.Add(0, 0, Vec3d(1.0, 1.0, 1.0)));
    const render::VoxelConeTracingSettings settings = Settings();
    const InstanceBatch batches[] = {Batch(0, 0, 0, 1)};
    const render::VoxelBatchInstance rows[] = {{0}};
    // 단계 0 페이지는 160 cm다: 페이지 (0, 0, 0)에는 묶음 0–15가 있다.
    render::VoxelPageUpdate update{0, IntVec3(0, 0, 0), 0};
    REQUIRE(render::BuildVoxelSlicePlan(bench.scene, bench.meshes, settings, update, batches, rows,
                                        bench.plan));
    for (uint32 slice = 0; slice < render::VoxelBrickSize; ++slice) {
        const Span<const render::VoxelSliceDraw> draws = bench.plan.Tile(0, slice);
        REQUIRE(draws.Size() == 1 && draws[0].rangeCount == 1);
        const RenderMeshSection& range = bench.plan.ranges[draws[0].firstRange];
        CHECK(range.firstIndex == slice * ClusterIndices && range.indexCount == ClusterIndices);
    }

    // y·z축은 첫 층에만 있고 모든 묶음이 구간 하나로 이어진다.
    const Span<const render::VoxelSliceDraw> across = bench.plan.Tile(1, 0);
    REQUIRE(across.Size() == 1 && across[0].rangeCount == 1);
    CHECK(bench.plan.ranges[across[0].firstRange].indexCount == 16 * ClusterIndices);
    CHECK(bench.plan.Tile(1, 1).IsEmpty() && bench.plan.Tile(2, 5).IsEmpty());

    // 페이지 4(640 cm부터)는 묶음 64–69와 그 뒤 빈 곳이다. 마지막 묶음은 index 셋이다.
    update.page = IntVec3(4, 0, 0);
    REQUIRE(render::BuildVoxelSlicePlan(bench.scene, bench.meshes, settings, update, batches, rows,
                                        bench.plan));
    const Span<const render::VoxelSliceDraw> last = bench.plan.Tile(0, 5);
    REQUIRE(last.Size() == 1 && last[0].rangeCount == 1);
    CHECK(bench.plan.ranges[last[0].firstRange].firstIndex == 69 * ClusterIndices);
    CHECK(bench.plan.ranges[last[0].firstRange].indexCount == 3);
    CHECK(bench.plan.Tile(0, 6).IsEmpty());

    // 겹치지 않는 페이지는 그리지 않는다.
    update.page = IntVec3(0, 3, 0);
    REQUIRE(render::BuildVoxelSlicePlan(bench.scene, bench.meshes, settings, update, batches, rows,
                                        bench.plan));
    CHECK(bench.plan.draws.IsEmpty());
}

// padding(WPO 최대 변위)은 묶음 상자를 그만큼 넓혀 옆 묶음까지 고른다. 위치를 바꾸지 않는 행은
// 0이다.
TEST(VoxelClusters_PaddingWidensTheChoice) {
    Bench bench;
    REQUIRE(bench.ready && bench.Add(0, 0, Vec3d(1.0, 1.0, 1.0)));
    CHECK(render::VoxelClusterPadding(bench.scene, 0, 10.0) == 0.0);
    // 페이지 1은 160 cm부터다: 묶음 16–31이고, 두 voxel(20 cm)을 넓히면 양쪽으로 둘씩 더 든다.
    const render::VoxelLocalToVoxel localToVoxel = render::ComputeVoxelLocalToVoxel(
        Settings(), 0, IntVec3(1, 0, 0), bench.scene.LocalToWorld(0));
    const render::RenderMesh* mesh = bench.meshes.Find(MeshId(0));
    REQUIRE(mesh != nullptr);
    Array<render::VoxelClusterHit> hits(bench.allocator);
    REQUIRE(render::FindVoxelClusters(*mesh, 0, localToVoxel, hits));
    REQUIRE(hits.Size() == 16);
    CHECK(hits[0].cluster == 16 && hits[15].cluster == 31);
    REQUIRE(render::FindVoxelClusters(*mesh, 0, localToVoxel, hits, 2.0));
    REQUIRE(hits.Size() == 20);
    CHECK(hits[0].cluster == 14 && hits[19].cluster == 33);
}

// 묶음이 없는 메시와 묶음 하나인 section은 인스턴스를 묶어 section 전체를 그린다. 겹치는 첫
// 인스턴스부터 마지막 인스턴스까지다. 묶음이 여럿이면 인스턴스마다 나눈다. rows가 짧으면 거부한다.
TEST(VoxelClusters_SlicePlanKeepsInstancing) {
    Bench bench;
    REQUIRE(bench.ready);
    // 행 0–2는 묶음 없는 메시(z 층 0·3·20 — 셋째는 페이지 밖), 행 3–4는 묶음 메시다.
    REQUIRE(bench.Add(0, 1, Vec3d(1.0, 1.0, 1.0)) && bench.Add(1, 1, Vec3d(1.0, 1.0, 31.0)) &&
            bench.Add(2, 1, Vec3d(1.0, 1.0, 201.0)) && bench.Add(3, 0, Vec3d(1.0, 1.0, 1.0)) &&
            bench.Add(4, 0, Vec3d(1.0, 1.0, 1.0)));
    const InstanceBatch batches[] = {Batch(1, 0, 0, 3), Batch(0, 0, 3, 2)};
    const render::VoxelBatchInstance rows[] = {{0}, {1}, {2}, {3}, {4}};
    const render::VoxelPageUpdate update{0, IntVec3(0, 0, 0), 0};
    REQUIRE(render::BuildVoxelSlicePlan(bench.scene, bench.meshes, Settings(), update, batches,
                                        rows, bench.plan));
    const Span<const render::VoxelSliceDraw> side = bench.plan.Tile(0, 0);
    REQUIRE(side.Size() == 3);
    CHECK(side[0].batch == 0 && side[0].instance == 0 && side[0].instanceCount == 2);
    CHECK(bench.plan.ranges[side[0].firstRange].indexCount == FirstIndices);
    CHECK(side[1].batch == 1 && side[1].instance == 0 && side[1].instanceCount == 1);
    CHECK(side[2].batch == 1 && side[2].instance == 1 && side[2].instanceCount == 1);
    // z 층 3에는 둘째 인스턴스만 있다.
    const Span<const render::VoxelSliceDraw> layer = bench.plan.Tile(2, 3);
    REQUIRE(layer.Size() == 1);
    CHECK(layer[0].batch == 0 && layer[0].instance == 1 && layer[0].instanceCount == 1);

    CHECK(render::BuildVoxelSlicePlan(bench.scene, bench.meshes, Settings(), update, batches,
                                      Span<const render::VoxelBatchInstance>(rows, 4), bench.plan)
              .Error() == ErrorCode::InvalidArgument);
}

// 인스턴스 묶음의 자리는 저마다의 행렬로 고른다(55.5절). 낱개 행과 같은 slice에 든다.
TEST(VoxelClusters_SlicePlanPlacesGroupSlots) {
    Bench bench;
    REQUIRE(bench.ready);
    // 자리 0–2는 z 층 0·3·20이다(셋째는 페이지 밖). 묶음 하나는 삼각형 묶음이 없는 메시, 하나는
    // 있는 메시다. primitive는 z로 10 cm(층 하나) 위에 있다.
    const render::RenderMaterialId both[] = {renderer_test::DrawSectionMaterials[0],
                                             renderer_test::DrawSectionMaterials[0]};
    for (uint32 row = 0; row < 2; ++row) {
        render::RenderInstanceAdd add{renderer_test::GroupId(row), {}};
        add.desc.kind = render::RenderInstanceKind::InstancedStaticMesh;
        add.desc.mesh = MeshId(1 - row);
        add.desc.localToWorld = Mat4d::Translation(Vec3d(0.0, 0.0, 10.0));
        add.desc.sectionMaterials = both;
        renderer_test::GroupUpdate update(bench.allocator, renderer_test::GroupId(row),
                                          renderer_test::GroupValues(3));
        update.Spawn(0, renderer_test::GroupLocalAt(1.0, 1.0, 1.0));
        update.Spawn(1, renderer_test::GroupLocalAt(1.0, 1.0, 31.0));
        update.Spawn(2, renderer_test::GroupLocalAt(1.0, 1.0, 201.0));
        REQUIRE(bench.scene.ApplyInstanceChanges(renderer_test::GroupChanges(update.View(), &add),
                                                 bench.meshes, bench.materials, ++bench.frame));
    }

    CHECK(render::VoxelInstanceLocalToWorld(bench.scene, render::VoxelBatchInstance{1, 2})
              .GetTranslation() == Vec3d(1.0, 1.0, 211.0));
    CHECK(render::VoxelInstanceLocalToWorld(bench.scene, render::VoxelBatchInstance{1})
              .GetTranslation() == Vec3d(0.0, 0.0, 10.0));
    const InstanceBatch batches[] = {Batch(1, 0, 0, 3), Batch(0, 0, 3, 3)};
    const render::VoxelBatchInstance rows[] = {{0, 0}, {0, 1}, {0, 2}, {1, 0}, {1, 1}, {1, 2}};
    const render::VoxelPageUpdate update{0, IntVec3(0, 0, 0), 0};
    REQUIRE(render::BuildVoxelSlicePlan(bench.scene, bench.meshes, Settings(), update, batches,
                                        rows, bench.plan));
    const Span<const render::VoxelSliceDraw> side = bench.plan.Tile(0, 0);
    REQUIRE(side.Size() == 3);
    CHECK(side[0].batch == 0 && side[0].instance == 0 && side[0].instanceCount == 2);
    CHECK(side[1].batch == 1 && side[1].instance == 0 && side[1].instanceCount == 1);
    CHECK(side[2].batch == 1 && side[2].instance == 1 && side[2].instanceCount == 1);
    // z 층 1에는 자리 0, 층 4에는 자리 1만 있다.
    for (uint32 slot = 0; slot < 2; ++slot) {
        const Span<const render::VoxelSliceDraw> layer = bench.plan.Tile(2, 1 + slot * 3);
        REQUIRE(layer.Size() == 2);
        CHECK(layer[0].batch == 0 && layer[0].instance == slot && layer[0].instanceCount == 1);
        CHECK(layer[1].batch == 1 && layer[1].instance == slot && layer[1].instanceCount == 1);
    }
}

// 묶음 수가 section 묶음 수의 합과 다르거나 상자가 뒤집혔거나 유한하지 않으면 메시를 받지 않는다.
TEST(VoxelClusters_MeshTableRejectsBrokenClusters) {
    ClusterMesh mesh;
    CHECK(render::ValidateRenderMeshDesc(mesh.desc));
    render::RenderMeshDesc shorter = mesh.desc;
    shorter.clusters = Span<const RenderMeshCluster>(mesh.clusters, FirstClusters);
    CHECK(render::ValidateRenderMeshDesc(shorter).Error() == ErrorCode::InvalidArgument);
    mesh.clusters[3].min.y = BoxSize + 1.0f;
    CHECK(render::ValidateRenderMeshDesc(mesh.desc).Error() == ErrorCode::InvalidArgument);
    const float infinity = platform::BitCast<float>(0x7F80'0000u);
    mesh.clusters[3].min.y = infinity;
    mesh.clusters[3].max.y = infinity;
    CHECK(render::ValidateRenderMeshDesc(mesh.desc).Error() == ErrorCode::InvalidArgument);
}

} // namespace voxel_clusters_tests_file
