#include "CapturedLogs.h"
#include "DistanceFieldSceneBench.h"
#include "RadiaTestScene.h"
#include "SplineMeshBench.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/RandomStream.h>
#include <Renderer/GpuInstanceGroups.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/VoxelMeshTracker.h>
#include <TestSupport/Test.h>

// 스플라인 메시의 GPU 테이블, 그리기 묶음과 소비자 시험이다(Docs/Design/Renderer 56.3·56.6·56.7절,
// 56.11절 시험 2–4): 곡선 자리, 묶음의 custom data와 섞임, 종류 바꿈, 가득 참, 재동기화, 정적
// 메시와 나뉨, velocity.
using namespace rocks;

namespace spline_mesh_gpu_scene_tests_file {

using render::InstanceBatch;
using render::MeshPass;
using render::NoGpuSceneRow;
using render::NoSplineMeshElement;
using render::RenderInstanceAdd;
using render::RenderInstanceId;
using render::SceneChangeList;
using render::SplineMeshElementCount;
using renderer_test::AllSlots;
using renderer_test::BentSpline;
using renderer_test::CapturedLogs;
using renderer_test::GroupBench;
using renderer_test::GroupId;
using renderer_test::GroupUpdate;
using renderer_test::GroupValues;
using renderer_test::InstanceAddOf;
using renderer_test::InstanceId;
using renderer_test::MakeLinePayload;
using renderer_test::PlainInstanceFlags;
using renderer_test::SplineAddOf;
using renderer_test::SplineBench;
using renderer_test::TranslationOf;

constexpr const char* TablesFullTemplate =
    "The instance group tables are full: groups with custom data and spline meshes wait until "
    "others are removed";

RenderInstanceAdd PlainAdd(uint32 index, double x = 0.0) noexcept {
    return InstanceAddOf(index, TranslationOf(x), PlainInstanceFlags, SplineBench::MeshId);
}

TEST(GpuScene_SplineMeshKeepsBothCurves) {
    SplineBench bench;
    REQUIRE(bench.ready);
    const RenderInstanceAdd adds[] = {SplineAddOf(0, Mat4d::Identity(), BentSpline(400.0f)),
                                      PlainAdd(1),
                                      SplineAddOf(2, Mat4d::Identity(), BentSpline(500.0f))};
    REQUIRE(bench.AddAll(adds));
    CHECK(bench.LinksItsCurve(0) && bench.LinksItsCurve(2));
    CHECK(bench.gpu.Groups().SplineElementOf(1) == NoSplineMeshElement);
    CHECK(bench.Row(bench.gpu.GpuRowOf(1))[render::GpuSceneBoundsExtentFloat4].w == 0.0f);
    CHECK(bench.gpu.Groups().SplineElementOf(0) != bench.gpu.Groups().SplineElementOf(2));
    CHECK(bench.StoredLength(0) == 400.0f && bench.StoredLength(0, true) == 400.0f);
    CHECK(bench.StoredLength(2) == 500.0f);

    // 갱신은 자리를 바꾸지 않고 그 행만 올린다. 다음 프레임에 이전 값이 따라온다.
    const uint32 element = bench.gpu.Groups().SplineElementOf(0);
    const uint64 uploaded = bench.uploadedRows;
    REQUIRE(bench.Bend(0, BentSpline(600.0f)));
    CHECK(bench.gpu.Groups().SplineElementOf(0) == element);
    CHECK(bench.StoredLength(0) == 600.0f && bench.StoredLength(0, true) == 400.0f);
    CHECK(bench.uploadedRows == uploaded + 1);
    const Vec3d extent = renderer_test::BentBounds(600.0f).extent;
    CHECK(bench.Row(bench.gpu.GpuRowOf(0))[render::GpuSceneBoundsExtentFloat4].x ==
          static_cast<float>(extent.x));
    REQUIRE(bench.Idle());
    CHECK(bench.StoredLength(0, true) == 600.0f && bench.uploadedRows == uploaded + 2);
    REQUIRE(bench.Idle());
    CHECK(bench.uploadedRows == uploaded + 2);
    CHECK(bench.StoredLength(2) == 500.0f);
}

// 행의 종류가 바뀌면 곡선의 자리를 놓거나 새로 얻는다. 놓은 자리는 격리 뒤에 다시 쓴다.
TEST(GpuScene_SplineMeshRowsChangeKind) {
    SplineBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.AddOne(SplineAddOf(0, Mat4d::Identity(), BentSpline(400.0f))));
    const uint32 first = bench.gpu.Groups().SplineElementOf(0);

    // 스플라인 → 보통 메시
    const RenderInstanceId old = InstanceId(0);
    RenderInstanceAdd plain = PlainAdd(0);
    plain.id = InstanceId(0, 2);
    SceneChangeList changes;
    changes.removes = Span<const RenderInstanceId>(&old, 1);
    changes.adds = Span<const RenderInstanceAdd>(&plain, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(bench.gpu.Groups().SplineElementOf(0) == NoSplineMeshElement);
    CHECK(bench.gpu.GpuRowOf(0) != NoGpuSceneRow);
    CHECK(bench.Row(bench.gpu.GpuRowOf(0))[render::GpuSceneBoundsExtentFloat4].w == 0.0f);

    // 보통 메시 → 스플라인. GPU가 읽던 자리는 아직 주지 않는다.
    const RenderInstanceId second = InstanceId(0, 2);
    const RenderInstanceAdd bent =
        SplineAddOf(0, Mat4d::Identity(), BentSpline(700.0f), PlainInstanceFlags, 3);
    changes.removes = Span<const RenderInstanceId>(&second, 1);
    changes.adds = Span<const RenderInstanceAdd>(&bent, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(bench.LinksItsCurve(0) && bench.StoredLength(0) == 700.0f);
    CHECK(bench.gpu.Groups().SplineElementOf(0) != first);

    // 스플라인 → 묶음 → 스플라인
    const RenderInstanceId third = InstanceId(0, 3);
    const RenderInstanceAdd group{GroupId(0, 4), bench.Desc(Mat4d::Identity())};
    const render::RenderInstanceGroupUpdate slots =
        AllSlots(GroupId(0, 4), GroupValues(10, 5), MakeLinePayload(bench.allocator, 10, 100.0, 5));
    changes = {};
    changes.removes = Span<const RenderInstanceId>(&third, 1);
    changes.adds = Span<const RenderInstanceAdd>(&group, 1);
    changes.instanceGroupUpdates = Span<const render::RenderInstanceGroupUpdate>(&slots, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(bench.gpu.GroupRowsOf(0).count == 64 && bench.gpu.GpuRowOf(0) == NoGpuSceneRow);
    CHECK(bench.gpu.Groups().SplineElementOf(0) == NoSplineMeshElement);
    CHECK(bench.SlotRow(0, 3)[render::GpuSceneBoundsExtentFloat4].w > 0.0f);

    const RenderInstanceId fourth = GroupId(0, 4);
    const RenderInstanceAdd last =
        SplineAddOf(0, Mat4d::Identity(), BentSpline(800.0f), PlainInstanceFlags, 5);
    changes = {};
    changes.removes = Span<const RenderInstanceId>(&fourth, 1);
    changes.adds = Span<const RenderInstanceAdd>(&last, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(bench.LinksItsCurve(0) && bench.StoredLength(0) == 800.0f);
    CHECK(bench.gpu.GroupRowsOf(0).count == 0);

    // 지우면 모두 돌아온다.
    REQUIRE(bench.RemoveOne(0, 5));
    CHECK(bench.gpu.Groups().SplineElementOf(0) == NoSplineMeshElement);
    REQUIRE(bench.Idle() && bench.Idle() && bench.Idle());
    REQUIRE(
        bench.AddOne(SplineAddOf(0, Mat4d::Identity(), BentSpline(900.0f), PlainInstanceFlags, 6)));
    CHECK(bench.gpu.Groups().SplineElementOf(0) == 0 && bench.StoredLength(0) == 900.0f);
}

// 무작위로 더하고, 휘고, 지운다. 묶음의 custom data와 같은 버퍼에서 서로의 값을 건드리지 않는다.
TEST(GpuScene_SplineMeshesShareTheTableWithGroups) {
    constexpr uint32 Rows = 24;
    constexpr uint32 Frames = 300;
    constexpr uint32 Splines = 16;
    constexpr uint32 GroupSlots = 70;
    constexpr uint32 CustomFloats = 5;
    SplineBench bench;
    REQUIRE(bench.ready);
    RandomStream random(56);
    uint32 generations[Rows] = {};
    bool alive[Rows] = {};
    float lengths[Rows] = {};
    float previous[Rows] = {};
    bool reset[Rows] = {};
    float nextLength = 1.0f;
    for (uint32 frame = 0; frame < Frames; ++frame) {
        Array<RenderInstanceAdd> adds(bench.allocator);
        Array<RenderInstanceId> removes(bench.allocator);
        Array<render::RenderSplineMeshUpdate> bends(bench.allocator);
        Array<render::RenderInstanceGroupUpdate> groups(bench.allocator);
        for (uint32 row = 0; row < Rows; ++row) {
            previous[row] = lengths[row];
            reset[row] = false;
            const bool isSpline = row < Splines;
            const double choice = random.NextDouble01();
            if (alive[row] && choice < 0.15) {
                REQUIRE(removes.TryPushBack(InstanceId(row, generations[row])));
                alive[row] = false;
            } else if (!alive[row] && choice < 0.5) {
                ++generations[row];
                alive[row] = true;
                reset[row] = true;
                lengths[row] = nextLength++;
                const RenderInstanceId id = InstanceId(row, generations[row]);
                if (isSpline) {
                    REQUIRE(adds.TryPushBack(SplineAddOf(row, Mat4d::Identity(),
                                                         BentSpline(lengths[row]),
                                                         PlainInstanceFlags, generations[row])));
                } else {
                    REQUIRE(adds.TryPushBack(RenderInstanceAdd{id, bench.Desc(Mat4d::Identity())}));
                    REQUIRE(groups.TryPushBack(AllSlots(
                        id, GroupValues(GroupSlots, CustomFloats),
                        MakeLinePayload(bench.allocator, GroupSlots, 10.0, CustomFloats))));
                }
            } else if (alive[row] && isSpline && choice < 0.6) {
                lengths[row] = nextLength++;
                REQUIRE(bends.TryPushBack(renderer_test::SplineUpdateOf(
                    row, BentSpline(lengths[row]), generations[row])));
            }
        }

        SceneChangeList changes;
        changes.adds = adds.View();
        changes.removes = removes.View();
        changes.splineMeshUpdates = bends.View();
        changes.instanceGroupUpdates = groups.View();
        REQUIRE(bench.Apply(changes));
        REQUIRE(bench.scene.ContractViolations() == 0);
        const Span<const shader::ShaderFloat4> custom = bench.custom.Float4s();
        for (uint32 row = 0; row < Rows; ++row) {
            if (!alive[row]) {
                CHECK(bench.gpu.Groups().SplineElementOf(row) == NoSplineMeshElement);
                continue;
            }

            if (row < Splines) {
                CHECK(bench.LinksItsCurve(row) && bench.StoredLength(row) == lengths[row]);
                CHECK(bench.StoredLength(row, true) == (reset[row] ? lengths[row] : previous[row]));
                continue;
            }

            const render::GpuInstanceGroupRows* held = bench.gpu.Groups().Find(row);
            REQUIRE(held != nullptr);
            bool same = true;
            for (uint32 slot = 0; slot < GroupSlots; ++slot) {
                const usize first = held->custom.first + usize{slot} * held->elementsPerSlot;
                same = same && custom[first].x == static_cast<float>(slot * 10) &&
                       custom[first + 1].x == static_cast<float>(slot * 10 + 4);
            }

            CHECK(same);
        }
    }
}

// 곡선 자리가 모자라면 곧은 메시로 그리지 않고 기다린다. 자리가 나면 들어온다.
TEST(GpuScene_SplineMeshWaitsWhenTheTableIsFull) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    SplineBench bench;
    REQUIRE(bench.ready);
    // 원소 버퍼에 곡선 넷이 들어가고 행은 다섯이 들어간다.
    constexpr uint32 Curves = 4;
    render::GpuScene gpu(bench.allocator,
                         render::GpuSceneDesc{64, renderer_test::GroupBenchFrameSlots,
                                              Curves * SplineMeshElementCount, 64});
    uint64 frame = 0;
    const auto apply = [&](const SceneChangeList& changes) noexcept {
        ++frame;
        const bool applied =
            bench.scene.ApplyInstanceChanges(changes, bench.meshes, bench.materials, frame) &&
            gpu.Update(bench.scene, bench.meshes, frame);
        gpu.MarkUploaded();
        gpu.Groups().MarkValuesUploaded();
        gpu.Groups().MarkCustomUploaded();
        return applied;
    };
    Array<RenderInstanceAdd> adds(bench.allocator);
    for (uint32 index = 0; index <= Curves; ++index) {
        REQUIRE(adds.TryPushBack(
            SplineAddOf(index, Mat4d::Identity(), BentSpline(100.0f + 100.0f * index))));
    }

    SceneChangeList adding;
    adding.adds = adds.View();
    REQUIRE(apply(adding));
    REQUIRE(gpu.WaitingRows().Size() == 1 && gpu.WaitingRows()[0] == Curves);
    CHECK(gpu.GpuRowOf(Curves) == NoGpuSceneRow);
    CHECK(gpu.Groups().SplineElementOf(Curves) == NoSplineMeshElement);
    CHECK(logs.Count(LogLevel::Error, TablesFullTemplate) == 1);

    // 기다리는 행도 새 곡선을 받는다.
    const render::RenderSplineMeshUpdate bend =
        renderer_test::SplineUpdateOf(Curves, BentSpline(900.0f));
    SceneChangeList bending;
    bending.splineMeshUpdates = Span<const render::RenderSplineMeshUpdate>(&bend, 1);
    REQUIRE(apply(bending));
    CHECK(gpu.WaitingRows().Size() == 1);
    CHECK(logs.Count(LogLevel::Error, TablesFullTemplate) == 1);

    const RenderInstanceId removed = InstanceId(1);
    SceneChangeList removing;
    removing.removes = Span<const RenderInstanceId>(&removed, 1);
    REQUIRE(apply(removing));
    CHECK(gpu.WaitingRows().Size() == 1);
    for (uint32 step = 0; step < 3 && !gpu.WaitingRows().IsEmpty(); ++step) {
        REQUIRE(apply({}));
    }

    REQUIRE(gpu.WaitingRows().IsEmpty());
    const uint32 element = gpu.Groups().SplineElementOf(Curves);
    REQUIRE(element == SplineMeshElementCount);
    const Span<const uint8> bytes = gpu.Groups().Custom().bytes;
    const auto* const stored = reinterpret_cast<const shader::ShaderFloat4*>(bytes.Data());
    CHECK(stored[element + render::SplineMeshEndPositionFloat4].x == 900.0f);
}

// 재동기화는 자리를 새로 정하고 모든 곡선을 다시 올린다.
TEST(GpuScene_SplineMeshSurvivesResync) {
    SplineBench bench;
    REQUIRE(bench.ready);
    const RenderInstanceAdd adds[] = {SplineAddOf(0, Mat4d::Identity(), BentSpline(400.0f)),
                                      SplineAddOf(1, Mat4d::Identity(), BentSpline(500.0f)),
                                      SplineAddOf(2, Mat4d::Identity(), BentSpline(600.0f))};
    REQUIRE(bench.AddAll(adds));
    REQUIRE(bench.RemoveOne(0));
    bench.gpu.RequestResync();
    REQUIRE(bench.Idle());
    CHECK(bench.LinksItsCurve(1) && bench.LinksItsCurve(2));
    CHECK(bench.StoredLength(1) == 500.0f && bench.StoredLength(2) == 600.0f);
    REQUIRE(bench.Bend(2, BentSpline(650.0f)));
    CHECK(bench.StoredLength(2) == 650.0f && bench.StoredLength(2, true) == 600.0f);
}

// 같은 메시라도 정적 메시와 정점 입력이 달라 나뉘고, 스플라인끼리는 하나로 모인다.
TEST(SplineMesh_BatchesApartFromStaticMeshes) {
    SplineBench bench;
    REQUIRE(bench.ready);
    render::RenderSplineMeshDesc mirrored = BentSpline(400.0f);
    mirrored.startScale.x = -1.0f;
    const RenderInstanceAdd adds[] = {
        PlainAdd(0), SplineAddOf(1, Mat4d::Identity(), BentSpline(400.0f)), PlainAdd(2),
        SplineAddOf(3, Mat4d::Identity(), BentSpline(500.0f)),
        SplineAddOf(4, Mat4d::Identity(), mirrored)};
    REQUIRE(bench.AddAll(adds));
    const uint32 rows[] = {0, 1, 2, 3, 4};
    Array<uint32> indices(bench.allocator);
    Array<InstanceBatch> batches(bench.allocator);
    const auto build = [&](MeshPass pass, bool movingOnly) noexcept {
        indices.Clear();
        batches.Clear();
        auto undrawn = render::AppendInstanceBatches(bench.scene, bench.gpu, rows, pass, 1024,
                                                     bench.allocator, indices, batches, movingOnly);
        return undrawn && undrawn.Value() == 0;
    };
    for (const MeshPass pass : {MeshPass::PositionDepth, MeshPass::BasePass}) {
        REQUIRE(build(pass, false));
        REQUIRE(batches.Size() == 3 && indices.Size() == 5);
        CHECK(!batches[0].splineMesh && batches[0].count == 2);
        CHECK(indices[0] == bench.gpu.GpuRowOf(0) && indices[1] == bench.gpu.GpuRowOf(2));
        CHECK(batches[1].splineMesh && batches[1].count == 2);
        CHECK(batches[1].cull == graphics::CullMode::Back);
        CHECK(indices[2] == bench.gpu.GpuRowOf(1) && indices[3] == bench.gpu.GpuRowOf(3));
        CHECK(batches[2].splineMesh && batches[2].count == 1);
        CHECK(batches[2].cull == graphics::CullMode::Front);
    }

    // velocity는 휜 행만이다. 변환은 그대로다.
    REQUIRE(build(MeshPass::Velocity, true) && batches.IsEmpty());
    REQUIRE(bench.Bend(3, BentSpline(520.0f)));
    CHECK(render::EveryInstanceHasVelocity(bench.scene, 3));
    REQUIRE(build(MeshPass::Velocity, true));
    REQUIRE(batches.Size() == 1 && indices.Size() == 1);
    CHECK(batches[0].splineMesh && indices[0] == bench.gpu.GpuRowOf(3));
    REQUIRE(bench.Idle() && build(MeshPass::Velocity, true));
    CHECK(batches.IsEmpty());
}

// VCT 장면은 스플라인 메시를 세지 않는다. 곧은 메시로 voxel을 채우면 빛이 틀린 자리에서 막힌다.
TEST(SplineMesh_StaysOutOfTheVoxelScene) {
    SplineBench bench;
    REQUIRE(bench.ready);
    render::VoxelConeTracingSettings settings;
    settings.levels = 1;
    render::VoxelMeshTracker tracker(bench.allocator);
    REQUIRE(tracker.Configure(settings));
    const auto occupied = [&]() noexcept {
        uint32 count = 0;
        for (const uint32 pages : tracker.Pages(false)) {
            count += pages;
        }

        return count;
    };
    REQUIRE(bench.AddOne(SplineAddOf(0, Mat4d::Identity(), BentSpline(100.0f))));
    REQUIRE(tracker.Update(bench.scene, Vec3d()));
    CHECK(occupied() == 0);
    REQUIRE(bench.AddOne(PlainAdd(1)));
    REQUIRE(tracker.Update(bench.scene, Vec3d()));
    CHECK(occupied() > 0);
}

// 거리장과 Radia 카드도 곧은 메시의 것이라 넣지 않는다.
TEST(SplineMesh_HasNoDistanceFieldOrCards) {
    const RenderInstanceAdd adds[] = {InstanceAddOf(0, Mat4d::Identity()),
                                      SplineAddOf(1, TranslationOf(300.0), BentSpline(100.0f))};
    renderer_test::DistanceFieldBench field;
    REQUIRE(field.ready && field.Add(adds) && field.Apply({}));
    CHECK(field.objects.ObjectCount() == 1);
    CHECK(field.objects.ObjectOf(1) == render::NoDistanceFieldObject);

    renderer_test::RadiaBench radia;
    REQUIRE(radia.ready && radia.Add(adds) && radia.Settle());
    CHECK(radia.radia.MeshCardsOf(0) != render::NoRadiaMeshCards);
    CHECK(radia.radia.MeshCardsOf(1) == render::NoRadiaMeshCards);
}

} // namespace spline_mesh_gpu_scene_tests_file
