#include "../../RenderBase/Tests/CapturedLogs.h"
#include "InstanceGroupBench.h"

#include <RenderData/SceneChangeList.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 인스턴스 묶음의 GPU Scene 행 시험이다(Docs/Design/Renderer 55.4절, RSI1): 구간의 크기와 옮기기,
// 줄이기, 모자랄 때, 버퍼 늘리기와 실패, 번호와 구간의 격리, 바깥 행, 재동기화. 무작위 대조는
// GpuSceneGroupModelTests다.
using namespace rocks;

namespace gpu_scene_group_tests_file {

using render::ElementRange;
using render::GpuInstanceGroupRows;
using render::GpuSceneExternalEntry;
using render::NoGpuSceneRow;
using render::RenderInstanceAdd;
using render::RenderInstanceId;
using render::SceneChangeList;
using render::testing::CapturedLogs;
using renderer_test::AllSlots;
using renderer_test::GroupBench;
using renderer_test::GroupId;
using renderer_test::GroupLocalAt;
using renderer_test::GroupUpdate;
using renderer_test::GroupValues;
using renderer_test::MakeLinePayload;

constexpr const char* FullTemplate =
    "GPU Scene is full: {Waiting} instances or groups wait for {Rows} more rows ({Free} of "
    "{Capacity} free; raise render.gpu_scene.max_instances, now at most {Maximum})";

// 자리 slotCount개인 묶음을 행 row에 추가한다.
bool AddLine(GroupBench& bench, uint32 row, uint32 slotCount, uint32 customDataCount = 0,
             uint32 generation = 1) noexcept {
    const RenderInstanceId id = GroupId(row, generation);
    return bench.Add(id, Mat4d::Identity(),
                     AllSlots(id, GroupValues(slotCount, customDataCount),
                              MakeLinePayload(bench.allocator, slotCount, 100.0, customDataCount)));
}

bool Remove(GroupBench& bench, const RenderInstanceId& id) noexcept {
    SceneChangeList changes;
    changes.removes = Span<const RenderInstanceId>(&id, 1);
    return bench.Apply(changes);
}

bool Idle(GroupBench& bench) noexcept {
    return bench.Apply(SceneChangeList{});
}

// 자리 slot의 행이 (100 × slot, 0, 0)에 있는가다.
bool IsLineRow(const GroupBench& bench, uint32 sceneRow, uint32 slot) noexcept {
    return bench.SlotRow(sceneRow, slot)[render::GpuSceneCurrentMatrixFloat4].w ==
           100.0f * static_cast<float>(slot);
}

TEST(GpuScene_GroupTakesOneRange) {
    GroupBench bench;
    REQUIRE(bench.ready);
    REQUIRE(AddLine(bench, 0, 70, 5));
    const ElementRange rows = bench.gpu.GroupRowsOf(0);
    // 64의 배수로 올린 구간이고 남는 행은 빈 행이다.
    CHECK(rows.first == 0 && rows.count == 128);
    CHECK(bench.gpu.GpuRowOf(0) == NoGpuSceneRow);
    CHECK(IsLineRow(bench, 0, 69) && bench.IsFree(70) && bench.IsFree(127));
    CHECK(bench.gpu.UploadRanges().Size() == 1);

    // custom 5개는 원소 둘이다.
    const GpuInstanceGroupRows* held = bench.gpu.Groups().Find(0);
    REQUIRE(held != nullptr);
    CHECK(held->elementsPerSlot == 2 && held->custom.count == 256 && held->number == 0);
    const Span<const shader::ShaderFloat4> custom = bench.custom.Float4s();
    CHECK(custom[held->custom.first + 69 * 2].w == 693.0f);
    CHECK(custom[held->custom.first + 69 * 2 + 1].x == 694.0f);
    CHECK(custom[held->custom.first + 69 * 2 + 1].y == 0.0f);

    // 자리 하나만 바꾸면 행 하나만 올린다. 멈춘 다음 프레임에 한 번 더 올린다.
    const uint64 uploaded = bench.uploadedRows;
    GroupUpdate update(bench.allocator, GroupId(0), GroupValues(70, 5));
    update.Place(40, GroupLocalAt(1.0, 0.0, 0.0));
    REQUIRE(bench.ApplyUpdate(update.View()));
    CHECK(bench.uploadedRows == uploaded + 1 && bench.gpu.GroupRowsOf(0).first == 0);
    REQUIRE(Idle(bench));
    CHECK(bench.uploadedRows == uploaded + 2);
    REQUIRE(Idle(bench));
    CHECK(bench.uploadedRows == uploaded + 2);
}

TEST(GpuScene_GroupMovesWhenItGrowsAndShrinks) {
    // 버퍼가 더 늘 수 있어야 새로 잡는 구간에 여유를 둔다.
    GroupBench bench(8192, 4096);
    REQUIRE(bench.ready);
    REQUIRE(AddLine(bench, 0, 64));
    CHECK(bench.gpu.GroupRowsOf(0).count == 64);

    // 구간을 넘으면 1.5배로 새로 잡고 모두 다시 올린다. 번호는 그대로다.
    GroupUpdate grow(bench.allocator, GroupId(0), GroupValues(65));
    grow.Spawn(64, GroupLocalAt(6400.0, 0.0, 0.0));
    REQUIRE(bench.ApplyUpdate(grow.View()));
    CHECK(bench.gpu.GroupRowsOf(0).first == 64 && bench.gpu.GroupRowsOf(0).count == 128);
    CHECK(bench.gpu.QuarantinedCount() == 64 && bench.IsFree(0) && bench.IsFree(63));
    CHECK(IsLineRow(bench, 0, 0) && IsLineRow(bench, 0, 64));
    CHECK(bench.gpu.Groups().Find(0)->number == 0);

    // 4배까지는 줄여 잡지 않는다.
    REQUIRE(AddLine(bench, 1, 1024));
    const uint32 first = bench.gpu.GroupRowsOf(1).first;
    REQUIRE(bench.ApplyUpdate(
        AllSlots(GroupId(1), GroupValues(256), MakeLinePayload(bench.allocator, 256, 100.0))));
    CHECK(bench.gpu.GroupRowsOf(1).first == first && bench.gpu.GroupRowsOf(1).count == 1024);
    CHECK(IsLineRow(bench, 1, 255) && bench.IsFree(first + 256) && bench.IsFree(first + 1023));
    REQUIRE(bench.ApplyUpdate(
        AllSlots(GroupId(1), GroupValues(100), MakeLinePayload(bench.allocator, 100, 100.0))));
    CHECK(bench.gpu.GroupRowsOf(1).first != first && bench.gpu.GroupRowsOf(1).count == 192);
    CHECK(IsLineRow(bench, 1, 99) && bench.IsFree(first));

    // 자리 0개가 되면 구간을 놓는다.
    REQUIRE(bench.ApplyUpdate(
        AllSlots(GroupId(1), GroupValues(0), MakeLinePayload(bench.allocator, 0, 1.0))));
    CHECK(bench.gpu.GroupRowsOf(1).count == 0 && bench.gpu.Groups().Find(1) == nullptr);
}

// 줄여 잡을 곳이 없으면 지금 구간으로 계속 그린다.
TEST(GpuScene_GroupKeepsItsRangeWhenItCannotShrink) {
    GroupBench bench(1024, 1024);
    REQUIRE(bench.ready);
    REQUIRE(AddLine(bench, 0, 1024));
    REQUIRE(bench.ApplyUpdate(
        AllSlots(GroupId(0), GroupValues(10), MakeLinePayload(bench.allocator, 10, 100.0))));
    CHECK(bench.gpu.GroupRowsOf(0).first == 0 && bench.gpu.GroupRowsOf(0).count == 1024);
    CHECK(bench.gpu.WaitingRows().IsEmpty());
    CHECK(IsLineRow(bench, 0, 9) && bench.IsFree(10));
}

// 상한에 닿으면 일부만 그리지 않고 기다리며, Error는 모자란 수가 바뀔 때만 쓴다.
TEST(GpuScene_GroupWaitsAtTheMaximum) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    GroupBench bench(256, 256);
    REQUIRE(bench.ready);
    REQUIRE(AddLine(bench, 0, 192));
    REQUIRE(AddLine(bench, 1, 100));
    CHECK(bench.gpu.GroupRowsOf(1).count == 0);
    REQUIRE(bench.gpu.WaitingRows().Size() == 1);
    CHECK(bench.gpu.WaitingRows()[0] == 1);
    CHECK(logs.Count(LogLevel::Error, FullTemplate) == 1);
    REQUIRE(Idle(bench));
    CHECK(logs.Count(LogLevel::Error, FullTemplate) == 1);
    REQUIRE(AddLine(bench, 2, 200));
    CHECK(logs.Count(LogLevel::Error, FullTemplate) == 2);

    // 다른 묶음을 지우면 격리가 끝난 뒤 갱신 없이도 들어온다.
    REQUIRE(Remove(bench, GroupId(2)));
    REQUIRE(Remove(bench, GroupId(0)));
    CHECK(bench.gpu.GroupRowsOf(1).count == 0);
    REQUIRE(Idle(bench));
    REQUIRE(Idle(bench));
    CHECK(bench.gpu.GroupRowsOf(1).count == 128 && bench.gpu.WaitingRows().IsEmpty());
    CHECK(IsLineRow(bench, 1, 99));
}

// 자라지 못한 묶음은 상한에서는 모두 그리지 않는다(일부만 그리면 어느 것이 빠졌는지 알 수 없다).
TEST(GpuScene_GroupLeavesWhenItCannotGrow) {
    GroupBench bench(128, 128);
    REQUIRE(bench.ready);
    REQUIRE(AddLine(bench, 0, 64));
    REQUIRE(AddLine(bench, 1, 64));
    GroupUpdate grow(bench.allocator, GroupId(0), GroupValues(65));
    grow.Spawn(64, GroupLocalAt(6400.0, 0.0, 0.0));
    REQUIRE(bench.ApplyUpdate(grow.View()));
    CHECK(bench.gpu.GroupRowsOf(0).count == 0 && bench.IsFree(0));
    CHECK(bench.gpu.WaitingRows().Size() == 1);
    CHECK(IsLineRow(bench, 1, 63));
}

// 셰이더가 읽는 묶음 값이다: 거리, 경계, 지금과 이전 프레임의 primitive 행렬(55.4절 테이블).
TEST(GpuScene_GroupValuesFollowThePrimitive) {
    GroupBench bench;
    REQUIRE(bench.ready);
    render::RenderInstanceGroupValues distances = GroupValues(2);
    distances.fadeStartDistance = 500.0f;
    distances.fadeEndDistance = 900.0f;
    distances.minDrawDistance = -1.0f;
    // float로 떨어지지 않는 자리다. 행렬은 float로 자른 위치를 뺀 나머지를 담는다.
    constexpr double Start = 1000000.03;
    constexpr double End = 3000000.07;
    const auto high = [](double x) noexcept { return static_cast<float>(x); };
    const auto low = [&high](double x) noexcept {
        return static_cast<float>(x - static_cast<double>(high(x)));
    };
    REQUIRE(low(Start) != 0.0f && low(End) != 0.0f);
    REQUIRE(bench.Add(GroupId(0), Mat4d::Translation(Vec3d(Start, 0.0, 0.0)),
                      AllSlots(GroupId(0), distances, MakeLinePayload(bench.allocator, 2, 100.0))));
    const auto value = [&bench](uint32 element) noexcept {
        const uint32 number = bench.gpu.Groups().Find(0)->number;
        return bench.values.Float4s()[number * render::InstanceGroupFloat4Count + element];
    };
    const shader::ShaderFloat4 limits = value(render::InstanceGroupDistanceFloat4);
    CHECK(limits.x == 500.0f && limits.y == 1.0f / 400.0f);
    CHECK(limits.z == 0.0f && limits.w == 810000.0f);
    CHECK(value(render::InstanceGroupRowsFloat4).x ==
          static_cast<float>(bench.gpu.GroupRowsOf(0).first));
    // 메시 상자 중심 X 1, 반 크기 X 10인 인스턴스가 X 0과 100에 있다.
    const float center = value(render::InstanceGroupBoundsCenterFloat4).x;
    const float extent = value(render::InstanceGroupBoundsExtentFloat4).x;
    CHECK(center > 50.99f && center < 51.01f && extent > 59.99f && extent < 60.01f);
    CHECK(value(render::InstanceGroupMatrixFloat4).w == low(Start));

    render::RenderInstanceTransform moved{GroupId(0), Mat4d::Translation(Vec3d(End, 0.0, 0.0)),
                                          Vec3d(End, 0.0, 0.0), false};
    SceneChangeList changes;
    changes.transforms = Span<const render::RenderInstanceTransform>(&moved, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(value(render::InstanceGroupMatrixFloat4).w == low(End));
    CHECK(value(render::InstanceGroupPreviousPositionFloat4).x == high(Start));
    CHECK(value(render::InstanceGroupPreviousMatrixFloat4).w == low(Start));
    // 멈춘 다음 프레임에 이전 값이 지금 값이 된다.
    REQUIRE(Idle(bench));
    CHECK(value(render::InstanceGroupPreviousPositionFloat4).x == high(End));
    CHECK(value(render::InstanceGroupPreviousMatrixFloat4).w == low(End));
}

// 셰이더의 거리 값이다(UE GetInstancingFadeOutParams·GetInstanceDrawDistanceMinMax).
TEST(GpuScene_GroupDistancesFollowUnreal) {
    render::RenderInstanceGroupValues values;
    values.fadeStartDistance = 500.0f;
    values.minDrawDistance = 100.0f;
    const auto matches = [&values](double scale, float x, float y, float z, float w) noexcept {
        const shader::ShaderFloat4 made = render::InstanceGroupDistances(values, scale);
        return made.x == x && made.y == y && made.z == z && made.w == w;
    };
    // 끝 거리가 없으면 자르지도 fade하지도 않는다.
    CHECK(matches(1.0, 0.0f, 0.0f, 0.0f, 0.0f));
    values.fadeEndDistance = 1000.0f;
    CHECK(matches(1.0, 500.0f, 1.0f / 500.0f, 10000.0f, 1000000.0f));
    CHECK(matches(2.0, 1000.0f, 1.0f / 1000.0f, 40000.0f, 4000000.0f));
    // 배율 0이면 모두 자른다. w 0은 끝 거리가 없다는 뜻이라 작은 양수다.
    const shader::ShaderFloat4 none = render::InstanceGroupDistances(values, 0.0);
    CHECK(none.w > 0.0f && none.w < 1.0f && none.z == 0.0f);
    // 끝이 시작보다 가까우면 기울기 1, 시작이 없으면 0이다.
    values.fadeEndDistance = 400.0f;
    CHECK(matches(1.0, 500.0f, 1.0f, 10000.0f, 160000.0f));
    values.fadeStartDistance = -1.0f;
    values.minDrawDistance = -1.0f;
    CHECK(matches(1.0, 0.0f, 0.0f, 0.0f, 160000.0f));
}

// 거리 배율이 바뀌면 거리로 자르는 묶음의 값만 다시 올린다. 인스턴스 행은 그대로다.
TEST(GpuScene_ViewDistanceScaleRewritesGroupValues) {
    GroupBench bench;
    REQUIRE(bench.ready);
    render::RenderInstanceGroupValues distances = GroupValues(2);
    distances.fadeEndDistance = 1000.0f;
    REQUIRE(bench.Add(GroupId(0), Mat4d::Identity(),
                      AllSlots(GroupId(0), distances, MakeLinePayload(bench.allocator, 2, 100.0))));
    REQUIRE(AddLine(bench, 1, 2));
    REQUIRE(Idle(bench));
    CHECK(bench.gpu.UploadRanges().IsEmpty());
    bench.scene.SetViewDistanceScale(0.5);
    REQUIRE(Idle(bench));
    CHECK(bench.gpu.UploadRanges().IsEmpty());
    REQUIRE(bench.scene.DirtyRows().Size() == 1);
    CHECK(bench.scene.DirtyRows()[0] == 0);
    const uint32 number = bench.gpu.Groups().Find(0)->number;
    CHECK(bench.values
              .Float4s()[number * render::InstanceGroupFloat4Count +
                         render::InstanceGroupDistanceFloat4]
              .w == 250000.0f);
}

// 상한에서는 여유를 두지 않아 남은 행을 다른 묶음이 쓴다.
TEST(GpuScene_GroupsShareTheLastRows) {
    GroupBench bench(704, 704);
    REQUIRE(bench.ready);
    REQUIRE(AddLine(bench, 0, 128));
    REQUIRE(AddLine(bench, 1, 128));
    // 192행씩이면 남은 448행에 둘 다 들어간다. 여유 1.5배(320행)로는 하나만 들어간다.
    const render::RenderInstanceGroupUpdate updates[] = {
        AllSlots(GroupId(0), GroupValues(192), MakeLinePayload(bench.allocator, 192, 100.0)),
        AllSlots(GroupId(1), GroupValues(192), MakeLinePayload(bench.allocator, 192, 100.0))};
    SceneChangeList changes;
    changes.instanceGroupUpdates = updates;
    REQUIRE(bench.Apply(changes));
    CHECK(bench.gpu.GroupRowsOf(0).count == 192 && bench.gpu.GroupRowsOf(1).count == 192);
    CHECK(bench.gpu.WaitingRows().IsEmpty() && IsLineRow(bench, 1, 191));
}

// 상한보다 큰 묶음은 버퍼를 늘리지 않고 바로 알린다.
TEST(GpuScene_OversizedGroupDoesNotGrowTheBuffer) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    GroupBench bench(1024, 128);
    REQUIRE(bench.ready);
    REQUIRE(AddLine(bench, 0, 64));
    REQUIRE(Idle(bench));
    REQUIRE(Idle(bench));
    const uint32 before = bench.bufferRows;
    REQUIRE(AddLine(bench, 1, 1025));
    REQUIRE(Idle(bench));
    REQUIRE(Idle(bench));
    CHECK(bench.bufferRows == before && bench.gpu.GroupRowsOf(1).count == 0);
    CHECK(logs.Count(LogLevel::Error, FullTemplate) == 1 && IsLineRow(bench, 0, 63));
}

// 버퍼는 두 프레임에 걸쳐 는다. 새 묶음은 한 프레임 늦고, 자라는 묶음은 그동안 옛 구간으로 그린다.
TEST(GpuScene_BufferGrowsOverTwoFrames) {
    GroupBench bench(100000, 64);
    REQUIRE(bench.ready);
    // 버퍼를 만들기 전에는 바로 는다.
    REQUIRE(AddLine(bench, 0, 64));
    CHECK(bench.bufferRows >= 64 && bench.gpu.GroupRowsOf(0).count == 64);
    REQUIRE(AddLine(bench, 1, 64));
    REQUIRE(Idle(bench));
    REQUIRE(Idle(bench));
    REQUIRE(bench.gpu.GroupRowsOf(1).count == 64);
    const uint32 before = bench.bufferRows;

    // 묶음 0이 크게 자라는 프레임에 옛 구간의 자리도 움직인다.
    GroupUpdate grow(bench.allocator, GroupId(0), GroupValues(1000));
    grow.Place(5, GroupLocalAt(-5.0, 0.0, 0.0));
    for (uint32 slot = 64; slot < 1000; ++slot) {
        grow.Spawn(slot, GroupLocalAt(100.0 * slot, 0.0, 0.0));
    }

    REQUIRE(bench.ApplyUpdate(grow.View()));
    CHECK(bench.bufferRows == before && bench.nextRows >= before + 1000);
    CHECK(bench.gpu.GroupRowsOf(0).count == 64);
    CHECK(bench.SlotRow(0, 5)[render::GpuSceneCurrentMatrixFloat4].w == -5.0f);

    // 다음 프레임에 다른 묶음의 자리가 움직여도 새 버퍼에 모든 행이 지금 값으로 있다. 옮겨 온 행은
    // 다시 올리지 않는다: 묶음 1에서 올리는 것은 움직인 자리 63뿐이다.
    GroupUpdate other(bench.allocator, GroupId(1), GroupValues(64));
    other.Place(63, GroupLocalAt(-63.0, 0.0, 0.0));
    REQUIRE(bench.ApplyUpdate(other.View()));
    CHECK(bench.bufferRows >= before + 1000 && bench.bufferRows == bench.gpu.Capacity());
    const uint32 still = bench.gpu.GroupRowsOf(1).first;
    for (const render::GpuSceneUploadRange& range : bench.gpu.UploadRanges()) {
        CHECK(range.firstRow >= still + 63 || range.firstRow + range.rowCount <= still);
    }

    CHECK(bench.gpu.GroupRowsOf(0).count >= 1000 && bench.gpu.WaitingRows().IsEmpty());
    CHECK(IsLineRow(bench, 0, 999) && IsLineRow(bench, 0, 4) && IsLineRow(bench, 1, 62));
    CHECK(bench.SlotRow(0, 5)[render::GpuSceneCurrentMatrixFloat4].w == -5.0f);
    CHECK(bench.SlotRow(1, 63)[render::GpuSceneCurrentMatrixFloat4].w == -63.0f);
    CHECK(bench.SlotRow(1, 63)[render::GpuScenePreviousMatrixFloat4].w == 6300.0f);
}

// 버퍼를 만들지 못하면 있는 행으로 계속 그리고 64 프레임 뒤에 다시 한다.
TEST(GpuScene_BufferGrowthFailureRetries) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    GroupBench bench(100000, 64);
    REQUIRE(bench.ready);
    REQUIRE(AddLine(bench, 0, 64));
    // 미리 늘린 버퍼를 먼저 받는다(만드는 프레임과 바꾸는 프레임).
    REQUIRE(Idle(bench));
    REQUIRE(Idle(bench));
    const uint32 before = bench.bufferRows;
    bench.growthFails = true;
    REQUIRE(AddLine(bench, 1, 1000));
    CHECK(bench.failedGrowths == 1 && bench.gpu.WantedRows() == bench.gpu.Capacity());
    // 앞 묶음은 그대로 그린다. 기다리는 묶음을 다음 갱신에서 알린다.
    REQUIRE(Idle(bench));
    CHECK(bench.failedGrowths == 1 && IsLineRow(bench, 0, 63));
    CHECK(logs.Count(LogLevel::Error, FullTemplate) == 1);
    for (uint32 frame = 0; frame < 62; ++frame) {
        REQUIRE(Idle(bench));
    }

    CHECK(bench.failedGrowths == 1);
    REQUIRE(Idle(bench));
    CHECK(bench.failedGrowths == 2 && bench.bufferRows == before);
    // 다시 해 본 뒤에도 모자란 수가 같으면 Error를 되풀이하지 않는다.
    REQUIRE(Idle(bench));
    CHECK(logs.Count(LogLevel::Error, FullTemplate) == 1);

    bench.growthFails = false;
    for (uint32 frame = 0; frame < 65; ++frame) {
        REQUIRE(Idle(bench));
    }

    CHECK(bench.gpu.GroupRowsOf(1).count >= 1000 && IsLineRow(bench, 1, 999));
}

// 같은 프레임에 지우고 다시 추가한 묶음은 다른 행, 다른 번호, 다른 custom data 구간을 받는다.
TEST(GpuScene_ReusedGroupRowTakesNewRanges) {
    GroupBench bench;
    REQUIRE(bench.ready);
    REQUIRE(AddLine(bench, 0, 64, 4));
    const RenderInstanceId removes[] = {GroupId(0)};
    const RenderInstanceAdd adds[] = {{GroupId(0, 2), bench.Desc(Mat4d::Identity())}};
    const render::RenderInstanceGroupUpdate updates[] = {
        AllSlots(GroupId(0, 2), GroupValues(64, 4), MakeLinePayload(bench.allocator, 64, 1.0, 4))};
    SceneChangeList changes;
    changes.removes = removes;
    changes.adds = adds;
    changes.instanceGroupUpdates = updates;
    REQUIRE(bench.Apply(changes));
    const GpuInstanceGroupRows* held = bench.gpu.Groups().Find(0);
    REQUIRE(held != nullptr);
    CHECK(held->rows.first == 64 && held->number == 1 && held->custom.first == 64);
    CHECK(bench.IsFree(0) && bench.IsFree(63) && bench.gpu.Groups().LiveCount() == 1);

    // 격리가 끝나면 앞 자리를 다시 준다.
    REQUIRE(Idle(bench));
    REQUIRE(Idle(bench));
    REQUIRE(AddLine(bench, 1, 64, 4));
    held = bench.gpu.Groups().Find(1);
    REQUIRE(held != nullptr);
    CHECK(held->rows.first == 0 && held->number == 0 && held->custom.first == 0);
}

// 버퍼가 바뀌는 프레임에 지우고 다시 추가해도 격리를 지킨다.
TEST(GpuScene_ReusedGroupRowTakesNewRangesWhileTheBufferGrows) {
    GroupBench bench(100000, 64);
    REQUIRE(bench.ready);
    REQUIRE(AddLine(bench, 0, 64));
    REQUIRE(AddLine(bench, 1, 1000));
    const uint32 grown = bench.nextRows;
    REQUIRE(grown > bench.bufferRows);
    const uint32 first = bench.gpu.GroupRowsOf(0).first;
    const RenderInstanceId removes[] = {GroupId(0)};
    const RenderInstanceAdd adds[] = {{GroupId(0, 2), bench.Desc(Mat4d::Identity())}};
    const render::RenderInstanceGroupUpdate updates[] = {
        AllSlots(GroupId(0, 2), GroupValues(8), MakeLinePayload(bench.allocator, 8, 100.0))};
    SceneChangeList changes;
    changes.removes = removes;
    changes.adds = adds;
    changes.instanceGroupUpdates = updates;
    REQUIRE(bench.Apply(changes));
    CHECK(bench.bufferRows == grown);
    CHECK(bench.gpu.GroupRowsOf(0).count == 64 && bench.gpu.GroupRowsOf(0).first != first);
    CHECK(IsLineRow(bench, 0, 7) && bench.IsFree(first));
}

// 장면 행의 종류가 바뀌면 낱개 행과 묶음 구간이 서로 자리를 넘긴다.
TEST(GpuScene_RowChangesBetweenMeshAndGroup) {
    GroupBench bench;
    REQUIRE(bench.ready);
    REQUIRE(AddLine(bench, 0, 10));
    const RenderInstanceId firstRemoves[] = {GroupId(0)};
    const RenderInstanceAdd meshes[] = {
        {GroupId(0, 2), bench.Desc(Mat4d::Identity(), render::RenderInstanceKind::StaticMesh)}};
    SceneChangeList toMesh;
    toMesh.removes = firstRemoves;
    toMesh.adds = meshes;
    REQUIRE(bench.Apply(toMesh));
    CHECK(bench.gpu.GroupRowsOf(0).count == 0 && bench.gpu.GpuRowOf(0) != NoGpuSceneRow);
    CHECK(bench.scene.InstanceGroup(0) == nullptr);

    const RenderInstanceId secondRemoves[] = {GroupId(0, 2)};
    const RenderInstanceAdd groups[] = {{GroupId(0, 3), bench.Desc(Mat4d::Identity())}};
    const render::RenderInstanceGroupUpdate updates[] = {
        AllSlots(GroupId(0, 3), GroupValues(10), MakeLinePayload(bench.allocator, 10, 100.0))};
    SceneChangeList toGroup;
    toGroup.removes = secondRemoves;
    toGroup.adds = groups;
    toGroup.instanceGroupUpdates = updates;
    REQUIRE(bench.Apply(toGroup));
    CHECK(bench.gpu.GpuRowOf(0) == NoGpuSceneRow && bench.gpu.GroupRowsOf(0).count == 64);
    CHECK(IsLineRow(bench, 0, 9));
}

// 바깥 행(지형)은 버퍼가 늘 수 있으면 NotReady로 다음 프레임에 다시 잡고, 새 버퍼에도 있다.
TEST(GpuScene_ExternalRowsFollowTheGrowingBuffer) {
    GroupBench bench(256, 64);
    REQUIRE(bench.ready);
    REQUIRE(AddLine(bench, 0, 64));
    GpuSceneExternalEntry entry;
    entry.localToWorld = Mat4d::Translation(Vec3d(7.0, 8.0, 9.0));
    auto row = bench.gpu.AcquireExternalRow(entry);
    if (!row) {
        CHECK(row.Error() == ErrorCode::NotReady);
        REQUIRE(Idle(bench));
        row = bench.gpu.AcquireExternalRow(entry);
    }

    REQUIRE(row.IsOk());
    REQUIRE(Idle(bench));
    CHECK(bench.Row(row.Value())[render::GpuSceneCurrentPositionFloat4].x == 7.0f);

    // 버퍼를 바꾼 뒤에도 그 행에 값이 있다.
    REQUIRE(AddLine(bench, 1, 128));
    REQUIRE(Idle(bench));
    REQUIRE(Idle(bench));
    CHECK(bench.gpu.Capacity() == 256 && bench.gpu.GroupRowsOf(1).count == 128);
    CHECK(bench.Row(row.Value())[render::GpuSceneCurrentPositionFloat4].z == 9.0f);

    // 상한까지 다 썼으면 CapacityExceeded다.
    bool exceeded = false;
    for (uint32 count = 0; count < 256 && !exceeded; ++count) {
        auto more = bench.gpu.AcquireExternalRow(entry);
        exceeded = !more && more.Error() == ErrorCode::CapacityExceeded;
        CHECK(more.IsOk() || exceeded);
    }

    CHECK(exceeded);
}

// 장치가 허용하는 원소 수가 설정보다 작으면 그만큼만 쓴다. 끝의 한 행은 볼륨 라이트맵 행이다.
TEST(GpuScene_DeviceLimitsTheRows) {
    SystemAllocator allocator;
    const render::GpuScene gpu(allocator, render::GpuSceneDesc{1u << 20, 2, 65536, 1u << 20});
    CHECK(gpu.Capacity() == 65536 / render::GpuSceneInstanceFloat4Count - 1);
}

// GPU Scene의 할당이 어디에서 실패해도 다음 Update가 잃은 변경까지 맞춘다.
TEST(GpuScene_GroupsResyncAfterAllocationFailure) {
    for (uint32 attempt = 1; attempt < 32; ++attempt) {
        GroupBench bench;
        REQUIRE(bench.ready);
        test::NFailAllocator failing(bench.allocator);
        render::GpuScene gpu(failing,
                             render::GpuSceneDesc{4096, renderer_test::GroupBenchFrameSlots});
        const auto apply = [&](const SceneChangeList& changes) noexcept {
            ++bench.frame;
            return bench.scene.ApplyInstanceChanges(changes, bench.meshes, bench.materials,
                                                    bench.frame) &&
                   gpu.Update(bench.scene, bench.meshes, bench.frame);
        };
        const auto add = [&](uint32 row, uint32 slots) noexcept {
            const RenderInstanceId id = GroupId(row);
            const RenderInstanceAdd added{id, bench.Desc(Mat4d::Identity())};
            const render::RenderInstanceGroupUpdate update = AllSlots(
                id, GroupValues(slots, 4), MakeLinePayload(bench.allocator, slots, 100.0, 4));
            SceneChangeList changes;
            changes.adds = Span<const RenderInstanceAdd>(&added, 1);
            changes.instanceGroupUpdates =
                Span<const render::RenderInstanceGroupUpdate>(&update, 1);
            return apply(changes);
        };
        REQUIRE(add(0, 64));
        gpu.MarkUploaded();
        failing.FailOnAttempt(attempt);
        const bool updated = add(1, 500);
        failing.DisableFailure();
        if (updated) {
            // 이 갱신의 할당 수를 넘었다.
            CHECK(attempt > 1);
            return;
        }

        CHECK(gpu.NeedsResync() && gpu.GroupRowsOf(1).count == 0);
        CHECK(gpu.GroupRowsOf(0).count == 64);
        REQUIRE(apply(SceneChangeList{}));
        gpu.MarkUploaded();
        CHECK(!gpu.NeedsResync() && gpu.GroupRowsOf(1).count == 512);
        CHECK(gpu.GroupRowsOf(0).first == 0 && gpu.Groups().LiveCount() == 2);
    }

    CHECK(false);
}

} // namespace gpu_scene_group_tests_file
