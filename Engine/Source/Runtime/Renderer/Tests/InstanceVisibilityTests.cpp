#include "InstanceGroupBench.h"

#include <Base/InitializerList.h>
#include <Core/Math/IntersectionOverlap.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Rotator.h>
#include <Renderer/InstanceVisibility.h>
#include <Renderer/InstanceWorldMatrix.h>
#include <Renderer/Renderer.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/ShadowViewConstants.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 묶음의 chunk 판정 시험이다(Docs/Design/Renderer 55.8절 시험 4, RSI2a). 핵심은 놓치지 않는 것이다:
// 인스턴스를 하나씩 판정한 답이 보임이면 그 chunk가 반드시 목록에 있어야 한다.
using namespace rocks;

namespace instance_visibility_tests_file {

using render::InstanceChunkSlots;
using render::RenderInstanceGroup;
using render::RenderInstanceGroupValues;
using render::RenderView;
using render::ShadowViewSetup;
using render::VisibleInstanceGroup;
using render::VisibleInstances;
using renderer_test::GroupBench;
using renderer_test::GroupId;
using renderer_test::GroupLocal;
using renderer_test::GroupLocalAt;
using renderer_test::GroupUpdate;
using renderer_test::GroupValues;

render::ViewDesc ViewAt(const Vec3d& location) noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.horizontalFov = math::HalfPi<double>;
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(1920, 1080);
    desc.bufferSize = IntVec2(1920, 1080);
    desc.cameraLocation = location;
    return desc;
}

bool HasChunk(const VisibleInstances& visible, const VisibleInstanceGroup& group,
              uint32 chunk) noexcept {
    for (const render::VisibleInstanceChunk& entry :
         visible.chunks.View().Slice(group.firstChunk, group.chunkCount)) {
        if (entry.chunk == chunk) {
            return true;
        }
    }

    return false;
}

// 항목의 수와 순번이 점유 bit와 맞는가다.
bool HasRightCounts(const RenderInstanceGroup& group, const VisibleInstances& visible,
                    const VisibleInstanceGroup& entry) noexcept {
    uint32 count = 0;
    bool right = true;
    for (const render::VisibleInstanceChunk& chunk :
         visible.chunks.View().Slice(entry.firstChunk, entry.chunkCount)) {
        right = right && chunk.firstInstance == count && group.OccupiedMask(chunk.chunk) != 0;
        count += static_cast<uint32>(
            platform::PlatformMath::PopCount64(group.OccupiedMask(chunk.chunk)));
    }

    return right && count == entry.instanceCount;
}

// chunk마다 한곳에 모인 인스턴스가 있는 묶음 둘을 만든다. 자리 일부는 비었다.
struct ClusterScene : GroupBench {
    static constexpr uint32 GroupCount = 2;
    static constexpr uint32 Chunks = 40;
    static constexpr double Spread = 20000.0;

    explicit ClusterScene(uint64 seed) noexcept : GroupBench(16384, 16384), random(seed) {
        RenderInstanceGroupValues limits = GroupValues(Chunks * InstanceChunkSlots);
        limits.fadeStartDistance = 5000.0f;
        limits.fadeEndDistance = 14000.0f;
        limits.minDrawDistance = 3000.0f;
        for (uint32 row = 0; row < GroupCount; ++row) {
            // 첫 묶음만 거리로 자른다.
            GroupUpdate update(allocator, GroupId(row),
                               row == 0 ? limits : GroupValues(Chunks * InstanceChunkSlots));
            for (uint32 chunk = 0; chunk < Chunks; ++chunk) {
                const Vec3d center = Point(Spread);
                for (uint32 slot = 0; slot < InstanceChunkSlots; ++slot) {
                    if (Unit() < 0.3) {
                        continue;
                    }

                    update.Spawn(chunk * InstanceChunkSlots + slot, Local(center + Point(300.0)));
                }
            }

            const Mat4d primitive =
                Transform(Rotator<double>(Unit() * 360.0, Unit() * 360.0, 0.0).ToQuaternion(),
                          Point(5000.0), Vec3d(1.5, 0.7, row == 0 ? 1.0 : -1.2))
                    .ToMatrix();
            ready = ready && Add(GroupId(row), primitive, update.View());
        }
    }

    double Unit() noexcept {
        return random.NextUInt32() / 4294967296.0;
    }

    Vec3d Point(double range) noexcept {
        return Vec3d((Unit() - 0.5) * range, (Unit() - 0.5) * range, (Unit() - 0.5) * range);
    }

    render::RenderInstanceMatrix Local(const Vec3d& at) noexcept {
        return GroupLocal(
            Transform(
                Rotator<double>(Unit() * 360.0, Unit() * 360.0, Unit() * 360.0).ToQuaternion(), at,
                Vec3d(0.5 + Unit(), 0.5 + Unit(), 0.5 + Unit()))
                .ToMatrix());
    }

    BoxSphereBounds<double> InstanceBounds(uint32 row, uint32 slot) const noexcept {
        const BoxSphereBounds<double> local{mesh.bounds.center, mesh.bounds.extent,
                                            mesh.bounds.sphereRadius};
        return TransformBoxSphereBounds(
            local, render::InstanceWorldMatrix(scene.InstanceGroup(row)->Local(slot),
                                               scene.LocalToWorld(row)));
    }

    RandomStream random;
};

// 셰이더의 거리 판정을 그대로 쓴 것이다.
bool IsInRange(const RenderInstanceGroupValues& values, const Vec3d& center,
               const RenderView& view) noexcept {
    const double distance = (center - view.cameraLocation).Length();
    const double scale = view.viewDistanceScale;
    return values.fadeEndDistance <= 0.0f || (distance <= values.fadeEndDistance * scale &&
                                              distance >= values.minDrawDistance * scale);
}

TEST(InstanceVisibility_KeepsEveryVisibleInstance) {
    SystemAllocator allocator;
    WorkerScheduler serial(allocator);
    WorkerScheduler parallel(allocator);
    WorkerSchedulerConfig config;
    config.workerCount = 3;
    REQUIRE(parallel.Start(config));
    ClusterScene bench(20261226);
    REQUIRE(bench.ready);
    const uint32 rows[] = {0, 1};
    uint32 selected = 0;
    uint32 missed = 0;
    constexpr uint32 ViewCount = 40;
    for (uint32 index = 0; index < ViewCount; ++index) {
        render::ViewDesc desc = ViewAt(bench.Point(ClusterScene::Spread));
        desc.cameraRotation =
            Rotator<double>((bench.Unit() - 0.5) * 120.0, bench.Unit() * 360.0, 0.0);
        const bool isOrthographic = index % 4 == 3;
        if (isOrthographic) {
            desc.projection = render::ViewProjection::Orthographic;
            desc.orthoWidth = 8000.0;
            desc.orthoFarPlane = 20000.0;
        }

        RenderView view = render::MakeRenderView(desc).Value();
        view.viewDistanceScale = 0.5 + bench.Unit();
        VisibleInstances visible(allocator);
        REQUIRE(render::SelectViewInstances(bench.scene, view, rows, serial, allocator, visible));
        REQUIRE(visible.groups.Size() == ClusterScene::GroupCount);
        for (const uint32 row : rows) {
            const RenderInstanceGroup& group = *bench.scene.InstanceGroup(row);
            const VisibleInstanceGroup* entry = visible.Find(row);
            REQUIRE(entry != nullptr);
            CHECK(HasRightCounts(group, visible, *entry));
            selected += entry->chunkCount;
            for (uint32 slot = 0; slot < group.SlotCount(); ++slot) {
                if (!group.IsOccupied(slot)) {
                    continue;
                }

                const BoxSphereBounds<double> bounds = bench.InstanceBounds(row, slot);
                const Vec3d origin = bounds.origin - view.cameraLocation;
                const Box<double> box(origin - bounds.boxExtent, origin + bounds.boxExtent);
                const bool isVisible = Overlap(view.frustum, box) == QueryResult::Hit &&
                                       IsInRange(group.Values(), bounds.origin, view);
                missed += isVisible && !HasChunk(visible, *entry, slot / InstanceChunkSlots);
            }
        }

        // worker가 나눠도 같은 목록이다.
        VisibleInstances again(allocator);
        REQUIRE(render::SelectViewInstances(bench.scene, view, rows, parallel, allocator, again));
        bool same = again.chunks.Size() == visible.chunks.Size();
        for (usize chunk = 0; chunk < visible.chunks.Size() && same; ++chunk) {
            same = again.chunks[chunk].chunk == visible.chunks[chunk].chunk &&
                   again.chunks[chunk].firstInstance == visible.chunks[chunk].firstInstance;
        }

        CHECK(same);
    }

    CHECK(missed == 0);
    // 하나도 거르지 않는 판정도 위를 통과한다. 화각 90도의 view는 절반도 보지 않는다.
    CHECK(selected > 0);
    CHECK(selected < ViewCount * ClusterScene::GroupCount * ClusterScene::Chunks / 2);
}

// worker마다의 몫이 묶음 중간에서 시작해도 같은 목록이다. chunk가 최소 batch의 세 배쯤이고 가운데에
// 자리가 없는 묶음이 있다.
TEST(InstanceVisibility_SplitsAcrossWorkers) {
    constexpr uint32 ChunkCounts[] = {1500, 0, 7, 1700};
    constexpr double Step = 100.0;
    GroupBench bench(262144, 262144);
    REQUIRE(bench.ready);
    uint32 chunks = 0;
    for (uint32 row = 0; row < 4; ++row) {
        GroupUpdate update(bench.allocator, GroupId(row),
                           GroupValues(ChunkCounts[row] * InstanceChunkSlots));
        // chunk마다 하나씩, 묶음마다 다른 자리다.
        for (uint32 chunk = 0; chunk < ChunkCounts[row]; ++chunk) {
            update.Spawn(chunk * InstanceChunkSlots + row, GroupLocalAt(Step * chunk, 0.0, 0.0));
        }

        REQUIRE(bench.Add(GroupId(row), Mat4d::Identity(), update.View()));
        chunks += ChunkCounts[row];
    }

    REQUIRE(chunks > 3 * render::InstanceVisibilityMinBatchChunks);
    WorkerScheduler serial(bench.allocator);
    WorkerScheduler parallel(bench.allocator);
    WorkerSchedulerConfig config;
    config.workerCount = 3;
    REQUIRE(parallel.Start(config));
    // 카메라는 X 100000에서 +X를 본다. 그 앞의 chunk만 보인다.
    const RenderView view = render::MakeRenderView(ViewAt(Vec3d(100000.0, 0.0, 0.0))).Value();
    const uint32 rows[] = {0, 1, 2, 3};
    VisibleInstances one(bench.allocator);
    VisibleInstances many(bench.allocator);
    REQUIRE(render::SelectViewInstances(bench.scene, view, rows, serial, bench.allocator, one));
    REQUIRE(render::SelectViewInstances(bench.scene, view, rows, parallel, bench.allocator, many));
    REQUIRE(one.groups.Size() == 4 && many.groups.Size() == 4);
    CHECK(one.groups[0].chunkCount > 400 && one.groups[0].chunkCount < 600);
    CHECK(one.groups[1].chunkCount == 0 && one.groups[2].chunkCount == 0);
    CHECK(one.groups[3].chunkCount > 600 && one.groups[3].chunkCount < 800);
    REQUIRE(one.chunks.Size() == many.chunks.Size());
    bool same = true;
    for (usize group = 0; group < one.groups.Size(); ++group) {
        same = same && one.groups[group].row == many.groups[group].row &&
               one.groups[group].firstChunk == many.groups[group].firstChunk &&
               one.groups[group].chunkCount == many.groups[group].chunkCount;
    }

    for (usize chunk = 0; chunk < one.chunks.Size(); ++chunk) {
        same = same && one.chunks[chunk].chunk == many.chunks[chunk].chunk &&
               one.chunks[chunk].firstInstance == many.chunks[chunk].firstInstance;
    }

    CHECK(same);
}

// 자리 64개씩 X 0과 X 10000에 모인 묶음이다.
bool AddTwoClusters(GroupBench& bench, const RenderInstanceGroupValues& distances) noexcept {
    RenderInstanceGroupValues values = distances;
    values.slotCount = 2 * InstanceChunkSlots;
    GroupUpdate update(bench.allocator, GroupId(0), values);
    for (uint32 slot = 0; slot < values.slotCount; ++slot) {
        update.Spawn(slot, GroupLocalAt(slot < InstanceChunkSlots ? 0.0 : 10000.0, 0.0, 0.0));
    }

    return bench.Add(GroupId(0), Mat4d::Identity(), update.View());
}

// 끝 거리와 최소 거리에 view 배율을 곱하고, 직교 view는 거리를 보지 않는다.
TEST(InstanceVisibility_DistanceCutsWholeChunks) {
    GroupBench bench;
    REQUIRE(bench.ready);
    RenderInstanceGroupValues distances;
    distances.fadeEndDistance = 5000.0f;
    REQUIRE(AddTwoClusters(bench, distances));
    WorkerScheduler scheduler(bench.allocator);
    VisibleInstances visible(bench.allocator);
    const uint32 rows[] = {0};
    // 카메라는 X −1000에서 +X를 본다. 두 무리는 1000과 11000 떨어졌다.
    render::ViewDesc desc = ViewAt(Vec3d(-1000.0, 0.0, 0.0));
    RenderView view = render::MakeRenderView(desc).Value();
    const auto count = [&]() noexcept {
        return render::SelectViewInstances(bench.scene, view, rows, scheduler, bench.allocator,
                                           visible)
                   ? visible.Find(0)->instanceCount
                   : 0u;
    };
    CHECK(count() == 64 && visible.chunks[0].chunk == 0);
    view.viewDistanceScale = 3.0;
    CHECK(count() == 128);
    view.viewDistanceScale = 0.1;
    CHECK(count() == 0 && visible.Find(0)->chunkCount == 0);
    desc.projection = render::ViewProjection::Orthographic;
    desc.orthoWidth = 1000.0;
    desc.orthoFarPlane = 50000.0;
    view = render::MakeRenderView(desc).Value();
    CHECK(count() == 64 && visible.chunks[0].chunk == 0);

    // 최소 거리는 끝 거리가 있을 때만 가까운 무리를 뺀다.
    view = render::MakeRenderView(ViewAt(Vec3d(-1000.0, 0.0, 0.0))).Value();
    GroupUpdate nearLimit(bench.allocator, GroupId(0), GroupValues(2 * InstanceChunkSlots));
    nearLimit.values.minDrawDistance = 2000.0f;
    REQUIRE(bench.ApplyUpdate(nearLimit.View()));
    CHECK(count() == 128);
    GroupUpdate bothLimits(bench.allocator, GroupId(0), nearLimit.values);
    bothLimits.values.fadeEndDistance = 50000.0f;
    REQUIRE(bench.ApplyUpdate(bothLimits.View()));
    CHECK(count() == 64 && visible.chunks[0].chunk == 1);
}

// 머티리얼이 정점을 옮기는 한도만큼 chunk 상자를 늘려서 본다.
TEST(InstanceVisibility_PadsForWorldOffset) {
    SystemAllocator allocator;
    renderer_test::TestMaterialOptions options;
    options.usesWpo = true;
    options.maxWorldPositionOffset = 500.0f;
    const renderer_test::TestMaterial waving(allocator, options);
    GroupBench bench;
    const render::RenderMaterialId wavingId{SlotHandle{1, 1}};
    REQUIRE(bench.ready && waving.ready);
    REQUIRE(bench.materials.table.Add(wavingId, waving.Desc()));
    GroupUpdate update(bench.allocator, GroupId(0), GroupValues(1));
    update.Spawn(0, GroupLocalAt(0.0, 0.0, 0.0));
    render::RenderInstanceAdd add{GroupId(0), bench.Desc(Mat4d::Identity())};
    render::SceneChangeList changes;
    changes.adds = Span<const render::RenderInstanceAdd>(&add, 1);
    changes.instanceGroupUpdates = Span<const render::RenderInstanceGroupUpdate>(&update.View(), 1);
    WorkerScheduler scheduler(bench.allocator);
    const uint32 rows[] = {0};
    // 카메라가 상자의 100 cm 앞에서 반대쪽을 본다.
    const RenderView view = render::MakeRenderView(ViewAt(Vec3d(111.0, 2.0, 3.0))).Value();
    const auto count = [&]() noexcept {
        VisibleInstances visible(bench.allocator);
        return render::SelectViewInstances(bench.scene, view, rows, scheduler, bench.allocator,
                                           visible)
                   ? visible.Find(0)->instanceCount
                   : 100u;
    };
    REQUIRE(bench.Apply(changes) && count() == 0);
    add.id = GroupId(0, 2);
    add.desc.sectionMaterials = Span<const render::RenderMaterialId>(&wavingId, 1);
    update.id = add.id;
    (void)update.View();
    const render::RenderInstanceId removed = GroupId(0);
    changes.removes = Span<const render::RenderInstanceId>(&removed, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(bench.scene.WorldOffsetExtent(0) == 500.0f && count() == 1);
}

// 그림자 view는 광원에 닿는 chunk를 고르고, 거리는 그림자를 보는 view 하나라도 범위 안이면
// 남긴다.
TEST(InstanceVisibility_ShadowsUseTheirViews) {
    GroupBench bench;
    REQUIRE(bench.ready);
    RenderInstanceGroupValues distances;
    distances.fadeEndDistance = 5000.0f;
    REQUIRE(AddTwoClusters(bench, distances));
    render::RenderLightDesc light;
    light.kind = render::RenderLightKind::Spot;
    light.position = Vec3d(10000.0, 0.0, 1000.0);
    // 광선을 거슬러 광원을 향하는 방향이다(아래로 비춘다).
    light.direction = Vec3d(0.0, 0.0, 1.0);
    light.tangent = Vec3d(1.0, 0.0, 0.0);
    light.attenuationRadius = 3000.0;
    light.castShadows = true;
    light.cosOuterCone = 0.8f;
    light.invCosConeDifference = 10.0f;
    const ShadowViewSetup setup =
        render::MakeSpotShadow(light, 0, 504, 1.0f, render::ShadowSettings());
    Array<render::RenderViewResult> views(bench.allocator);
    REQUIRE(views.TryEmplaceBack(bench.allocator) && views.TryEmplaceBack(bench.allocator));
    views[0].view = render::MakeRenderView(ViewAt(Vec3d())).Value();
    views[1].view = render::MakeRenderView(ViewAt(Vec3d(9000.0, 0.0, 0.0))).Value();
    WorkerScheduler scheduler(bench.allocator);
    VisibleInstances visible(bench.allocator);
    const uint32 rows[] = {0};
    double threshold = 0.0;
    bool cachesStatic = false;
    const auto count = [&](usize first, usize viewCount) noexcept {
        return render::SelectShadowInstances(
                   bench.scene, setup, views.View().Slice(first, viewCount), threshold,
                   cachesStatic, rows, scheduler, bench.allocator, visible)
                   ? visible.Find(0)->instanceCount
                   : 0u;
    };
    // 광원은 X 10000의 무리에만 닿는다. 첫 view에서는 멀고 둘째 view에서는 가깝다.
    CHECK(count(0, 1) == 0 && count(1, 1) == 64 && count(0, 2) == 64);
    CHECK(visible.chunks[0].chunk == 1);
    // 가장 큰 인스턴스가 작게 보이면 chunk를 뺀다. 한 화면에서라도 크면 남고, 화면이 없으면 크기로
    // 빼지 않는다.
    const render::InstanceChunk& distant = bench.scene.InstanceGroup(0)->Chunk(1);
    const double nearest = 1000.0;
    views[1].view.cameraLocation = Vec3d(distant.relativeMin.x - nearest, 0.0, 0.0);
    threshold = distant.largestRadius / nearest * 0.99;
    CHECK(count(1, 1) == 64);
    threshold = 1.0;
    views[1].view.cameraLocation.x = distant.relativeMin.x - distant.largestRadius * 2.0;
    CHECK(count(1, 1) == 0 && count(0, 0) == 64);
    // 이 묶음은 거리에 따라 달라지므로(끝 거리) 정적 그림자를 저장하는 그림자에서도 뺀다.
    cachesStatic = true;
    CHECK(count(1, 1) == 0);
    cachesStatic = false;
    views[1].view.cameraLocation.x = distant.relativeMin.x - distant.largestRadius * 0.5;
    CHECK(count(1, 1) == 64 && count(0, 2) == 64);
    threshold = 0.0;
    // 거리를 보는 view가 없으면 거리로 빼지 않는다. 직교 view의 거리도 본다.
    CHECK(count(0, 0) == 64);
    views[0].view.projection = render::ViewProjection::Orthographic;
    CHECK(count(0, 1) == 0);
}

// 정적 그림자를 저장하는 그림자는 정적 묶음을 크기로 빼지 않는다. 묶음이 어느 몫에 있는지는 묻지
// 않으므로, LOD가 굳기 전에 움직임 몫에 있는 동안에도 고른 인스턴스가 같다.
TEST(InstanceVisibility_CachedShadowsKeepSmallStaticGroups) {
    GroupBench bench;
    REQUIRE(bench.ready);
    REQUIRE(AddTwoClusters(bench, RenderInstanceGroupValues{}));
    render::RenderInstanceDesc movable = bench.Desc(Mat4d::Identity());
    movable.flags |= render::RenderInstanceMovable;
    const render::RenderInstanceAdd add{GroupId(1), movable};
    render::SceneChangeList changes;
    changes.adds = Span<const render::RenderInstanceAdd>(&add, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(render::ShadowCasterSizeThreshold(bench.scene, 0, false, 0.5) == 0.5);
    CHECK(render::ShadowCasterSizeThreshold(bench.scene, 0, true, 0.5) == 0.0);
    CHECK(render::ShadowCasterSizeThreshold(bench.scene, 1, true, 0.5) == 0.5);

    render::RenderLightDesc light;
    light.kind = render::RenderLightKind::Spot;
    light.position = Vec3d(10000.0, 0.0, 1000.0);
    light.direction = Vec3d(0.0, 0.0, 1.0);
    light.tangent = Vec3d(1.0, 0.0, 0.0);
    light.attenuationRadius = 3000.0;
    light.castShadows = true;
    light.cosOuterCone = 0.8f;
    light.invCosConeDifference = 10.0f;
    const ShadowViewSetup setup =
        render::MakeSpotShadow(light, 0, 504, 1.0f, render::ShadowSettings());
    Array<render::RenderViewResult> views(bench.allocator);
    REQUIRE(views.TryEmplaceBack(bench.allocator));
    views[0].view = render::MakeRenderView(ViewAt(Vec3d())).Value();
    WorkerScheduler scheduler(bench.allocator);
    VisibleInstances visible(bench.allocator);
    const uint32 rows[] = {0};
    const auto count = [&](bool cachesStatic) noexcept {
        return render::SelectShadowInstances(bench.scene, setup, views.View(), 1.0, cachesStatic,
                                             rows, scheduler, bench.allocator, visible)
                   ? visible.Find(0)->instanceCount
                   : 1u;
    };
    CHECK(count(false) == 0 && count(true) == 64);
}

// 그림자의 거리를 재는 화면은 종류마다 정해져 있고, 상수에 담지 못하는 묶음은 거리로 빼지 않는다.
TEST(InstanceVisibility_ShadowDistanceViews) {
    SystemAllocator allocator;
    Array<render::RenderViewResult> views(allocator);
    for (usize index = 0; index < render::MaxShadowCullCameras + 2; ++index) {
        REQUIRE(views.TryEmplaceBack(allocator));
        views[index].view = render::MakeRenderView(ViewAt(Vec3d())).Value();
    }

    render::ShadowViewGroup group;
    group.firstView = 1;
    group.viewCount = render::MaxShadowCullCameras;
    ShadowViewSetup setup;
    setup.contextView = 2;
    const auto measured = [&](render::ShadowViewKind kind) noexcept {
        setup.kind = kind;
        return render::ShadowDistanceViews(views.View(), group, setup);
    };
    const Span<const render::RenderViewResult> own = measured(render::ShadowViewKind::Cascade);
    CHECK(own.Size() == 1 && own.Data() == &views[2]);
    CHECK(measured(render::ShadowViewKind::VoxelSun).IsEmpty());
    for (const render::ShadowViewKind kind :
         {render::ShadowViewKind::Spot, render::ShadowViewKind::PointFace,
          render::ShadowViewKind::Object}) {
        const Span<const render::RenderViewResult> all = measured(kind);
        CHECK(all.Size() == render::MaxShadowCullCameras && all.Data() == &views[1]);
        CHECK(render::ShadowInstanceDistanceViews(all).Size() == render::MaxShadowCullCameras);
    }

    group.viewCount = render::MaxShadowCullCameras + 1;
    CHECK(render::ShadowInstanceDistanceViews(measured(render::ShadowViewKind::Spot)).IsEmpty());
    group.viewCount = 2;
    views[2].view.projection = render::ViewProjection::Orthographic;
    CHECK(render::ShadowInstanceDistanceViews(measured(render::ShadowViewKind::Spot)).Size() == 2);
}

// 그림자 상수의 카메라는 그림자 정점이 쓰는 원점에서 잰 위치다. 남는 칸은 0이다.
TEST(InstanceVisibility_ShadowCullCameras) {
    SystemAllocator allocator;
    Array<render::RenderViewResult> views(allocator);
    for (usize index = 0; index < 2; ++index) {
        REQUIRE(views.TryEmplaceBack(allocator));
        views[index].view =
            render::MakeRenderView(ViewAt(Vec3d(1.0e7 + 300.0 * index, 20.0, 5.0))).Value();
    }

    render::ShadowDepthConstants constants;
    constants.shadowLinearDepth = {1.0f, 2.0f, 9.0f, 4.0f};
    constants.shadowCullCameras[3] = {7.0f, 7.0f, 7.0f, 7.0f};
    render::WriteShadowCullCameras(views.View(), Vec3d(1.0e7, 0.0, 0.0),
                                   constants.shadowCullCameras, constants.shadowLinearDepth.z);
    CHECK(constants.shadowLinearDepth.x == 1.0f && constants.shadowLinearDepth.y == 2.0f);
    CHECK(constants.shadowLinearDepth.z == 2.0f && constants.shadowLinearDepth.w == 4.0f);
    CHECK(constants.shadowCullCameras[0].x == 0.0f && constants.shadowCullCameras[0].y == 20.0f);
    CHECK(constants.shadowCullCameras[1].x == 300.0f && constants.shadowCullCameras[1].z == 5.0f);
    CHECK(constants.shadowCullCameras[3].x == 0.0f && constants.shadowCullCameras[3].w == 0.0f);
    render::WriteShadowCullCameras({}, Vec3d(), constants.shadowCullCameras,
                                   constants.shadowLinearDepth.z);
    CHECK(constants.shadowLinearDepth.z == 0.0f && constants.shadowCullCameras[1].x == 0.0f);
}

// 거리에 따라 깊이가 달라지는 묶음과 움직일 수 있는 묶음은 그림자 캐시에 담지 않는다.
TEST(InstanceVisibility_ShadowCacheKeepsFixedGroups) {
    GroupBench bench;
    REQUIRE(bench.ready);
    REQUIRE(AddTwoClusters(bench, RenderInstanceGroupValues{}));
    CHECK(!render::ShadowCasterOftenMoving(bench.scene, 0));
    GroupUpdate fade(bench.allocator, GroupId(0), GroupValues(2 * InstanceChunkSlots));
    // 끝 거리가 없으면 시작 거리와 최소 거리는 아무것도 바꾸지 않는다.
    fade.values.fadeStartDistance = 100.0f;
    fade.values.minDrawDistance = 50.0f;
    REQUIRE(bench.ApplyUpdate(fade.View()));
    CHECK(!render::ShadowCasterOftenMoving(bench.scene, 0));
    GroupUpdate cut(bench.allocator, GroupId(0), fade.values);
    cut.values.fadeEndDistance = 200.0f;
    REQUIRE(bench.ApplyUpdate(cut.View()));
    CHECK(render::ShadowCasterOftenMoving(bench.scene, 0));
    // 가상 그림자는 거리로 자르는 묶음도 캐시한다.
    CHECK(!render::ShadowCasterAnimates(bench.scene, 0));

    render::RenderInstanceDesc movable = bench.Desc(Mat4d::Identity());
    movable.flags |= render::RenderInstanceMovable;
    const render::RenderInstanceAdd add{GroupId(1), movable};
    render::SceneChangeList changes;
    changes.adds = Span<const render::RenderInstanceAdd>(&add, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(render::ShadowCasterOftenMoving(bench.scene, 1));
    // 거리에 따라 달라지는 묶음은 Mobility를 바꿔도 캐시에 들지 못한다(43.5h절).
    CHECK(render::ShadowCasterMovableOnly(bench.scene, 1));
    CHECK(!render::ShadowCasterMovableOnly(bench.scene, 0));
}

} // namespace instance_visibility_tests_file
