#include "../../RenderBase/Tests/CapturedLogs.h"
#include "DistanceFieldSceneBench.h"
#include "InstanceGroupBench.h"
#include "RendererTestInstances.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <Renderer/DistanceFieldScene.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RenderInstanceGroup.h>
#include <Renderer/SceneInstance.h>
#include <Shared/DistanceFieldSceneLayout.h>
#include <TestSupport/Test.h>

// 인스턴스 묶음의 거리장 객체 시험이다(Docs/Design/Renderer 55.5절 RSI3b). 인스턴스마다 객체
// 하나이고, 같은 곳에 낱개로 놓은 메시와 같은 칸을 쓴다.
using namespace rocks;
using namespace rocks::render;

namespace distance_field_instance_tests_file {

using Bench = renderer_test::DistanceFieldBench;
using renderer_test::AllSlots;
using renderer_test::GroupAddOf;
using renderer_test::GroupChanges;
using renderer_test::GroupId;
using renderer_test::GroupLocal;
using renderer_test::GroupLocalAt;
using renderer_test::GroupUpdate;
using renderer_test::GroupValues;
using renderer_test::InstanceAddOf;
using renderer_test::InstanceId;
using renderer_test::MakeLinePayload;
using renderer_test::PlainInstanceFlags;
using renderer_test::TranslationOf;

constexpr double SlotSpacing = 300.0;

bool AreNear(float left, float right) noexcept {
    return math::Abs(left - right) <= 1.0e-4f * math::Max(1.0f, math::Abs(right));
}

// 두 객체의 칸이 GPU Scene 행만 빼고 같은가다.
bool IsSameObject(Span<const shader::ShaderFloat4> left,
                  Span<const shader::ShaderFloat4> right) noexcept {
    for (uint32 at = 0; at < DistanceFieldObjectFloat4Count; ++at) {
        const shader::ShaderFloat4& a = left[at];
        const shader::ShaderFloat4& b = right[at];
        if (!AreNear(a.x, b.x) || !AreNear(a.y, b.y) || !AreNear(a.z, b.z) ||
            (at != DistanceFieldObjectExtent && !AreNear(a.w, b.w))) {
            return false;
        }
    }

    return true;
}

// 객체와 GPU Scene 행이 서로를 가리키는가다. 행을 기다리는 객체는 -1이다.
bool AreGpuRowsLinked(const Bench& bench) noexcept {
    const Span<const uint32> table = bench.objects.GpuRowObjects();
    uint32 waiting = 0;
    for (uint32 object = 0; object < bench.objects.ObjectCount(); ++object) {
        const SceneInstance instance{bench.objects.SceneRowOf(object),
                                     bench.objects.SlotOf(object)};
        const uint32 gpuRow = SceneInstanceGpuRow(bench.gpu, instance);
        const float written = bench.RowOf(object)[DistanceFieldObjectExtent].w;
        if (bench.objects.ObjectOf(instance.row, instance.slot) != object) {
            return false;
        }

        if (gpuRow == NoGpuSceneRow) {
            ++waiting;
            if (written != -1.0f) {
                return false;
            }
        } else if (written != static_cast<float>(gpuRow) || gpuRow >= table.Size() ||
                   table[gpuRow] != object) {
            return false;
        }
    }

    uint32 listed = 0;
    for (const uint32 object : table) {
        listed += object != NoDistanceFieldObject ? 1u : 0u;
    }

    return listed + waiting == bench.objects.ObjectCount();
}

// 모든 인스턴스를 같은 행렬의 낱개로 놓은 새 장면과 견준다. 메시와 플래그는 모두 기본값이다.
bool MatchesSingles(Bench& bench) noexcept {
    Array<RenderInstanceAdd> adds(bench.allocator);
    Array<SceneInstance> instances(bench.allocator);
    for (uint32 row = 0; row < bench.scene.RowCount(); ++row) {
        if (!bench.scene.IsRowAlive(row)) {
            continue;
        }

        const RenderInstanceGroup* group = bench.scene.InstanceGroup(row);
        const uint32 slots = group != nullptr ? group->SlotCount() : 1;
        for (uint32 slot = 0; slot < slots; ++slot) {
            if (group != nullptr && !group->IsOccupied(slot)) {
                if (bench.objects.ObjectOf(row, slot) != NoDistanceFieldObject) {
                    return false;
                }

                continue;
            }

            const SceneInstance instance{row, slot};
            GroupUpdate::Push(adds, InstanceAddOf(static_cast<uint32>(adds.Size()),
                                                  SceneInstanceToWorld(bench.scene, instance)));
            GroupUpdate::Push(instances, instance);
        }
    }

    Bench singles(1024);
    if (!singles.ready || !singles.Add(adds.View()) ||
        singles.objects.ObjectCount() != bench.objects.ObjectCount()) {
        return false;
    }

    for (uint32 index = 0; index < instances.Size(); ++index) {
        const uint32 object = bench.objects.ObjectOf(instances[index].row, instances[index].slot);
        const uint32 expected = singles.objects.ObjectOf(index);
        if ((object == NoDistanceFieldObject) != (expected == NoDistanceFieldObject)) {
            return false;
        }

        if (object != NoDistanceFieldObject &&
            !IsSameObject(bench.RowOf(object), singles.RowOf(expected))) {
            return false;
        }
    }

    return AreGpuRowsLinked(bench);
}

// 모든 자리가 X로 SlotSpacing 간격인 묶음을 넣는다.
bool AddLine(Bench& bench, uint32 row, uint32 slotCount, double y = 0.0) noexcept {
    const RenderInstanceAdd add = GroupAddOf(row, TranslationOf(0.0, y));
    const RenderInstanceGroupUpdate update =
        AllSlots(GroupId(row), GroupValues(slotCount),
                 MakeLinePayload(bench.allocator, slotCount, SlotSpacing));
    return bench.Apply(GroupChanges(update, &add));
}

uint32 DirtyRowCount(const Bench& bench) noexcept {
    uint32 count = 0;
    for (const ElementRange& range : bench.objects.DirtyRows()) {
        count += range.count;
    }

    return count;
}

// 회전·비균일 배율·거울상·너무 납작한 인스턴스와 빈 자리가 섞인 묶음이다.
TEST(DistanceFieldInstances_MatchSingleMeshes) {
    Bench bench(1024);
    REQUIRE(bench.ready);
    const Quatd turn = Quatd::FromUnitAxisAngle(Vec3d(0.6, 0.0, 0.8), 0.7);
    const Mat4d root = Mat4d::Scale(Vec3d::Splat(1.5)) * MakeRotation(turn) *
                       Mat4d::Translation(Vec3d(1000.0, 200.0, -300.0));
    GroupUpdate update(bench.allocator, GroupId(0), GroupValues(6));
    update.Spawn(0, GroupLocalAt(0.0, 0.0, 0.0));
    update.Spawn(1, GroupLocal(Mat4d::Scale(Vec3d(2.0, 0.5, 1.0)) * MakeRotation(turn) *
                               Mat4d::Translation(Vec3d(500.0, 0.0, 0.0))));
    update.Spawn(2, GroupLocal(Mat4d::Scale(Vec3d(-1.0, 1.0, 1.0)) *
                               Mat4d::Translation(Vec3d(0.0, 600.0, 0.0))));
    // 자리 3은 비어 있고, 4는 축 하나가 너무 납작하다.
    update.Spawn(4, GroupLocal(Mat4d::Scale(Vec3d(1.0, 1.0, 0.1 * DistanceFieldMinObjectScale))));
    update.Spawn(5, GroupLocalAt(-700.0, 10.0, 20.0));
    const RenderInstanceAdd adds[] = {GroupAddOf(0, root), InstanceAddOf(1, TranslationOf(5000.0))};
    SceneChangeList changes = GroupChanges(update.View());
    changes.adds = adds;
    REQUIRE(bench.Apply(changes));
    CHECK(bench.objects.ObjectCount() == 5);
    CHECK(bench.objects.ObjectOf(0, 3) == NoDistanceFieldObject &&
          bench.objects.ObjectOf(0, 4) == NoDistanceFieldObject &&
          bench.objects.ObjectOf(1) != NoDistanceFieldObject);
    CHECK(MatchesSingles(bench));

    // 묶음이 움직이면 모든 인스턴스가 따라간다.
    bench.objects.MarkUploaded();
    REQUIRE(bench.Move(0, root * TranslationOf(0.0, 5000.0)));
    CHECK(DirtyRowCount(bench) == 4 && !bench.objects.EverythingChanged());
    CHECK(MatchesSingles(bench));
}

// 바뀐 자리의 객체만 고치고, 빈 자리는 빼고, 다시 찬 자리는 넣는다.
TEST(DistanceFieldInstances_FollowTheChangedSlots) {
    Bench bench(1024);
    REQUIRE(bench.ready && AddLine(bench, 0, 8));
    REQUIRE(bench.objects.ObjectCount() == 8);
    // 멈춘 다음 프레임의 갱신까지 흘려보낸다.
    REQUIRE(bench.Apply(SceneChangeList{}) && bench.Apply(SceneChangeList{}));
    bench.objects.MarkUploaded();

    GroupUpdate move(bench.allocator, GroupId(0), GroupValues(8));
    move.Place(2, GroupLocalAt(600.0, 4000.0, 0.0));
    REQUIRE(bench.Apply(GroupChanges(move.View())));
    REQUIRE(bench.objects.DirtyRows().Size() == 1);
    CHECK((bench.objects.DirtyRows()[0] == ElementRange{bench.objects.ObjectOf(0, 2), 1}));
    CHECK(bench.objects.ModifiedStaticBounds().Size() == 2 &&
          bench.objects.ModifiedMovingBounds().IsEmpty());
    CHECK(MatchesSingles(bench));

    // 자리 0을 비우면 마지막 객체가 그 번호로 온다.
    REQUIRE(bench.Apply(SceneChangeList{}) && bench.Apply(SceneChangeList{}));
    bench.objects.MarkUploaded();
    const uint32 emptied = bench.objects.ObjectOf(0, 0);
    const SceneInstance last{bench.objects.SceneRowOf(7), bench.objects.SlotOf(7)};
    REQUIRE(emptied != 7);
    GroupUpdate empty(bench.allocator, GroupId(0), GroupValues(8));
    GroupUpdate::Push(empty.emptied, 0u);
    REQUIRE(bench.Apply(GroupChanges(empty.View())));
    CHECK(bench.objects.ObjectCount() == 7 &&
          bench.objects.ObjectOf(0, 0) == NoDistanceFieldObject);
    CHECK(bench.objects.ObjectOf(last.row, last.slot) == emptied);
    CHECK(bench.objects.ModifiedStaticBounds().Size() == 1);
    CHECK(MatchesSingles(bench));

    // 새 인스턴스가 그 자리를 다시 쓴다.
    GroupUpdate spawn(bench.allocator, GroupId(0), GroupValues(8));
    spawn.Spawn(0, GroupLocalAt(-900.0, 0.0, 0.0), 0.0f, 2);
    REQUIRE(bench.Apply(GroupChanges(spawn.View())));
    CHECK(bench.objects.ObjectCount() == 8 && bench.objects.ObjectOf(0, 0) == 7);
    CHECK(MatchesSingles(bench));

    // 모든 자리를 바꾸며 줄이면 남는 자리의 객체가 없어진다.
    REQUIRE(bench.Apply(GroupChanges(
        AllSlots(GroupId(0), GroupValues(3), MakeLinePayload(bench.allocator, 3, SlotSpacing)))));
    CHECK(bench.objects.ObjectCount() == 3);
    CHECK(MatchesSingles(bench));
}

// 행 단위의 변화다: 빼기 조건, 지우기, 같은 적용에 다시 쓴 행.
TEST(DistanceFieldInstances_FollowTheRow) {
    Bench bench(1024);
    REQUIRE(bench.ready && AddLine(bench, 0, 5) && AddLine(bench, 1, 3, 2000.0));
    REQUIRE(bench.objects.ObjectCount() == 8);
    RenderInstanceFlagsUpdate flags{InstanceId(0),
                                    PlainInstanceFlags | RenderInstanceNoDistanceField};
    SceneChangeList changes;
    changes.flagUpdates = Span<const RenderInstanceFlagsUpdate>(&flags, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(bench.objects.ObjectCount() == 3 && AreGpuRowsLinked(bench));
    CHECK(bench.objects.ObjectOf(0, 4) == NoDistanceFieldObject);

    // 자리는 바뀌지 않았어도 모두 다시 들어간다.
    flags.flags = PlainInstanceFlags;
    REQUIRE(bench.Apply(changes));
    CHECK(bench.objects.ObjectCount() == 8 && MatchesSingles(bench));

    for (uint32 generation = 2; generation < 5; ++generation) {
        const RenderInstanceId removed = InstanceId(0, generation - 1);
        const RenderInstanceId id = InstanceId(0, generation);
        const RenderInstanceAdd add =
            GroupAddOf(0, TranslationOf(0.0, -3000.0 * generation), PlainInstanceFlags, generation);
        const RenderInstanceGroupUpdate update = AllSlots(
            id, GroupValues(generation), MakeLinePayload(bench.allocator, generation, SlotSpacing));
        SceneChangeList reuse = GroupChanges(update, &add);
        reuse.removes = Span<const RenderInstanceId>(&removed, 1);
        REQUIRE(bench.Apply(reuse));
        CHECK(bench.objects.ObjectCount() == 3 + generation && MatchesSingles(bench));
    }

    REQUIRE(bench.Remove(1));
    CHECK(bench.objects.ObjectCount() == 4 && MatchesSingles(bench));
    CHECK(bench.streaming.Stats().activeAssets == 1);
    const RenderInstanceId last = InstanceId(0, 4);
    SceneChangeList removal;
    removal.removes = Span<const RenderInstanceId>(&last, 1);
    REQUIRE(bench.Apply(removal));
    CHECK(bench.objects.ObjectCount() == 0 && bench.streaming.Stats().activeAssets == 0);
}

// 묶음이 커져 GPU Scene 구간이 옮겨지면, 바뀌지 않은 인스턴스의 객체도 새 행을 가리킨다.
TEST(DistanceFieldInstances_FollowTheMovedGpuRange) {
    Bench bench(1024);
    REQUIRE(bench.ready && AddLine(bench, 0, 64) && AddLine(bench, 1, 2, 2000.0));
    REQUIRE(bench.Apply(SceneChangeList{}) && bench.Apply(SceneChangeList{}));
    const uint32 first = bench.gpu.GroupRowsOf(0).first;
    bench.objects.MarkUploaded();
    GroupUpdate grow(bench.allocator, GroupId(0), GroupValues(65));
    grow.Spawn(64, GroupLocalAt(64.0 * SlotSpacing, 0.0, 0.0));
    REQUIRE(bench.Apply(GroupChanges(grow.View())));
    REQUIRE(bench.gpu.GroupRowsOf(0).first != first);
    CHECK(bench.objects.ObjectCount() == 67);
    // 행 1의 두 객체는 그대로다.
    CHECK(DirtyRowCount(bench) == 65);
    CHECK(MatchesSingles(bench));
    // 전역 거리장의 object grid가 옛 행을 담고 있으므로 옮겨진 인스턴스의 자리도 다시 합친다.
    CHECK(bench.objects.ModifiedStaticBounds().Size() == 65);
}

// 묶음이 GPU Scene 구간을 잃으면 객체는 행을 기다리고, 다시 받으면 새 행을 가리킨다.
TEST(DistanceFieldInstances_FollowTheLostGpuRange) {
    Bench bench(128);
    REQUIRE(bench.ready && AddLine(bench, 0, 64) && AddLine(bench, 1, 64, 2000.0));
    REQUIRE(bench.gpu.GroupRowsOf(0).count == 64 && bench.gpu.GroupRowsOf(1).count == 64);
    REQUIRE(bench.Apply(SceneChangeList{}));
    bench.objects.MarkUploaded();
    GroupUpdate grow(bench.allocator, GroupId(0), GroupValues(65));
    grow.Spawn(64, GroupLocalAt(64.0 * SlotSpacing, 0.0, 0.0));
    REQUIRE(bench.Apply(GroupChanges(grow.View())));
    REQUIRE(bench.gpu.GroupRowsOf(0).count == 0);
    CHECK(bench.objects.ObjectCount() == 129 && DirtyRowCount(bench) == 65);
    CHECK(bench.objects.ModifiedStaticBounds().Size() == 65);
    CHECK(MatchesSingles(bench));

    // 놓은 행을 다른 메시가 받아도 옛 객체를 가리키지 않는다.
    const RenderInstanceAdd single = InstanceAddOf(2, TranslationOf(0.0, 5000.0));
    REQUIRE(bench.Add(Span<const RenderInstanceAdd>(&single, 1)));
    for (uint32 step = 0; step < 8 && bench.gpu.GpuRowOf(2) == NoGpuSceneRow; ++step) {
        REQUIRE(bench.Apply(SceneChangeList{}));
    }

    REQUIRE(bench.gpu.GpuRowOf(2) != NoGpuSceneRow);
    CHECK(AreGpuRowsLinked(bench));
    REQUIRE(bench.Remove(1) && bench.Remove(2));
    bool filled = false;
    for (uint32 step = 0; step < 8 && !filled; ++step) {
        bench.objects.MarkUploaded();
        REQUIRE(bench.Apply(SceneChangeList{}));
        filled = bench.gpu.GroupRowsOf(0).count != 0;
        CHECK(bench.objects.ModifiedStaticBounds().Size() == (filled ? 65u : 0u));
    }

    CHECK(filled && MatchesSingles(bench));
}

// GPU Scene 구간을 기다리는 묶음은 받은 적용에 모두 올린다.
TEST(DistanceFieldInstances_FillLateGpuRows) {
    Bench bench(64);
    REQUIRE(bench.ready && AddLine(bench, 0, 64) && AddLine(bench, 1, 3, 2000.0));
    REQUIRE(bench.objects.ObjectCount() == 67 && bench.gpu.GroupRowsOf(1).count == 0);
    CHECK(MatchesSingles(bench));
    REQUIRE(bench.Remove(0));
    bool filled = bench.gpu.GroupRowsOf(1).count != 0;
    CHECK(!filled);
    for (uint32 step = 0; step < 8 && !filled; ++step) {
        bench.objects.MarkUploaded();
        REQUIRE(bench.Apply(SceneChangeList{}));
        filled = bench.gpu.GroupRowsOf(1).count != 0;
        CHECK(DirtyRowCount(bench) == (filled ? 3u : 0u));
        CHECK(bench.objects.ModifiedStaticBounds().Size() == (filled ? 3u : 0u));
    }

    CHECK(filled && MatchesSingles(bench));
}

// 적용을 놓치면 묶음도 처음부터 다시 훑는다.
TEST(DistanceFieldInstances_ResyncAfterMissedApplies) {
    Bench bench(1024);
    REQUIRE(bench.ready && AddLine(bench, 0, 4));
    GroupUpdate missed(bench.allocator, GroupId(0), GroupValues(6));
    GroupUpdate::Push(missed.emptied, 1u);
    missed.Place(0, GroupLocalAt(0.0, 900.0, 0.0));
    missed.Spawn(5, GroupLocalAt(0.0, -900.0, 0.0));
    REQUIRE(bench.ApplyScene(GroupChanges(missed.View())));
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(bench.objects.EverythingChanged() && bench.objects.ObjectCount() == 4);
    CHECK(MatchesSingles(bench));
}

// 객체 수의 상한을 넘으면 앞의 것만 두고 한 번 알린다.
TEST(DistanceFieldInstances_StopAtTheObjectLimit) {
    render::testing::CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    Bench bench(1024, 3);
    REQUIRE(bench.ready && AddLine(bench, 0, 5) && AddLine(bench, 1, 2, 2000.0));
    CHECK(bench.objects.ObjectCount() == 3 && AreGpuRowsLinked(bench));
    CHECK(bench.objects.ObjectOf(0, 2) != NoDistanceFieldObject &&
          bench.objects.ObjectOf(0, 3) == NoDistanceFieldObject);
    CHECK(logs.Count(LogLevel::Warning,
                     "A scene has more than {Count} distance field objects; the rest cast no "
                     "distance field shadows or indirect light (reported once)") == 1);
}

} // namespace distance_field_instance_tests_file
