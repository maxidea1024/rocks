#include "InstanceGroupBench.h"

#include <Core/Math/Rotator.h>
#include <Platform/PlatformMath.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/SceneVisibility.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include <string.h>

// 인스턴스 묶음의 장면 쪽 데이터 시험이다(Docs/Design/Renderer 55.2·55.3절, RSI1): 이전 변환의 모든
// 경우, 계약 위반, 비우기, 상자, 지운 묶음, 할당 실패.
using namespace rocks;

namespace render_instance_group_tests_file {

using render::RenderInstanceGroup;
using render::RenderInstanceGroupUpdate;
using render::RenderInstanceGroupValues;
using render::RenderInstanceId;
using render::RenderInstancePayload;
using render::RenderInstanceSlotTeleport;
using render::RenderInstanceTransform;
using render::SceneChangeList;
using renderer_test::AllSlots;
using renderer_test::GroupBench;
using renderer_test::GroupId;
using renderer_test::GroupLocalAt;
using renderer_test::GroupUpdate;
using renderer_test::GroupValues;
using renderer_test::MakeLinePayload;
using renderer_test::SameLocal;

// 이전 local의 X 이동이다.
float PreviousX(const RenderInstanceGroup& group, uint32 slot) noexcept {
    return group.PreviousLocal(slot).columns[0][3];
}

float CurrentX(const RenderInstanceGroup& group, uint32 slot) noexcept {
    return group.Local(slot).columns[0][3];
}

// 자리 slotCount개가 X로 100 cm씩 놓인 묶음 하나가 있는 장면이다.
struct LineScene : GroupBench {
    explicit LineScene(uint32 slotCount, uint32 customDataCount = 0) noexcept {
        ready =
            ready && Add(Id, Mat4d::Identity(),
                         AllSlots(Id, GroupValues(slotCount, customDataCount),
                                  MakeLinePayload(allocator, slotCount, 100.0, customDataCount)));
    }

    const RenderInstanceGroup& Group() const noexcept {
        return *scene.InstanceGroup(0);
    }

    static constexpr RenderInstanceId Id{SlotHandle{0, 1}};
};

TEST(RenderInstanceGroup_PreviousTransformsOfFewSlots) {
    LineScene bench(100);
    REQUIRE(bench.ready);
    // 새 자리는 움직이지 않은 것이다.
    CHECK(!bench.Group().HasMoving());
    CHECK(bench.Group().AllChanged(bench.frame));

    // 보통 이동, teleport, 다시 준 자리가 한 갱신에 있다.
    GroupUpdate update(bench.allocator, LineScene::Id, GroupValues(100));
    update.Place(10, GroupLocalAt(5.0, 0.0, 0.0));
    update.Place(3, GroupLocalAt(6.0, 0.0, 0.0), RenderInstanceSlotTeleport);
    update.Spawn(7, GroupLocalAt(7.0, 0.0, 0.0), 0.25f, 2);
    REQUIRE(bench.ApplyUpdate(update.View()));
    CHECK(PreviousX(bench.Group(), 10) == 1000.0f && CurrentX(bench.Group(), 10) == 5.0f);
    CHECK(PreviousX(bench.Group(), 3) == 6.0f && PreviousX(bench.Group(), 7) == 7.0f);
    CHECK(bench.Group().IsMoving(10));
    CHECK(!bench.Group().IsMoving(3) && !bench.Group().IsMoving(7) && !bench.Group().IsMoving(0));
    CHECK(bench.Group().Generation(7) == 2 && bench.Group().Random(7) == 0.25f);
    CHECK(!bench.Group().AllChanged(bench.frame));
    CHECK(!bench.Group().ChangedSlots(bench.frame).IsEmpty());

    // 이어서 움직이면 이전은 바로 앞 프레임의 값이다.
    GroupUpdate next(bench.allocator, LineScene::Id, GroupValues(100));
    next.Place(10, GroupLocalAt(8.0, 0.0, 0.0));
    REQUIRE(bench.ApplyUpdate(next.View()));
    CHECK(PreviousX(bench.Group(), 10) == 5.0f && CurrentX(bench.Group(), 10) == 8.0f);

    // 멈춘 다음 프레임에 이전 = 현재이고 그 자리를 다시 올린다. 그 뒤에는 바뀌는 것이 없다.
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(PreviousX(bench.Group(), 10) == 8.0f && !bench.Group().HasMoving());
    REQUIRE(bench.Group().ChangedSlots(bench.frame).Size() == 1);
    CHECK(bench.Group().ChangedSlots(bench.frame)[0] == 10);
    CHECK(bench.scene.DirtyRows().Size() == 1);
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(bench.Group().ChangedSlots(bench.frame).IsEmpty());
    CHECK(bench.scene.DirtyRows().IsEmpty());
    CHECK(bench.scene.ContractViolations() == 0);
}

TEST(RenderInstanceGroup_PreviousTransformsOfMostSlots) {
    LineScene bench(8);
    REQUIRE(bench.ready);
    // 절반이 넘으면 모든 자리의 이전 행렬을 담는다. 움직이지 않은 자리는 이전 = 현재다.
    GroupUpdate update(bench.allocator, LineScene::Id, GroupValues(8));
    for (uint32 slot = 0; slot < 6; ++slot) {
        update.Place(slot, GroupLocalAt(1.0 + slot, 0.0, 0.0),
                     slot == 5 ? uint8{RenderInstanceSlotTeleport} : uint8{0});
    }

    REQUIRE(bench.ApplyUpdate(update.View()));
    for (uint32 slot = 0; slot < 5; ++slot) {
        CHECK(PreviousX(bench.Group(), slot) == 100.0f * static_cast<float>(slot));
        CHECK(bench.Group().IsMoving(slot));
    }

    for (uint32 slot = 5; slot < 8; ++slot) {
        CHECK(!bench.Group().IsMoving(slot));
        CHECK(SameLocal(bench.Group().PreviousLocal(slot), bench.Group().Local(slot)));
    }

    // 모든 자리의 이전 값이 지금 값이 되므로 모든 자리를 다시 올린다.
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(bench.Group().AllChanged(bench.frame) && !bench.Group().HasMoving());
    CHECK(PreviousX(bench.Group(), 0) == 1.0f);
}

TEST(RenderInstanceGroup_PreviousTransformsOfEverySlot) {
    LineScene bench(70);
    REQUIRE(bench.ready);
    // 이어지는 이동이다.
    REQUIRE(bench.ApplyUpdate(
        AllSlots(LineScene::Id, GroupValues(70), MakeLinePayload(bench.allocator, 70, 200.0), 0)));
    CHECK(PreviousX(bench.Group(), 69) == 6900.0f && CurrentX(bench.Group(), 69) == 13800.0f);

    // 자리마다의 표시가 있다: 짝수는 teleport다.
    SharedPtr<RenderInstancePayload> mixed = MakeLinePayload(bench.allocator, 70, 300.0);
    for (uint32 slot = 0; slot < 70; ++slot) {
        GroupUpdate::Push(mixed->flags,
                          slot % 2 == 0 ? uint8{RenderInstanceSlotTeleport} : uint8{0});
    }

    REQUIRE(bench.ApplyUpdate(AllSlots(LineScene::Id, GroupValues(70), Move(mixed), 0)));
    CHECK(PreviousX(bench.Group(), 68) == 20400.0f && PreviousX(bench.Group(), 69) == 13800.0f);

    // 모두 teleport면 움직인 자리가 없다.
    REQUIRE(bench.ApplyUpdate(AllSlots(LineScene::Id, GroupValues(70),
                                       MakeLinePayload(bench.allocator, 70, 400.0),
                                       RenderInstanceSlotTeleport)));
    CHECK(!bench.Group().HasMoving() && PreviousX(bench.Group(), 69) == 27600.0f);
    CHECK(bench.scene.ContractViolations() == 0);
}

// primitive만 움직이거나 인스턴스만 움직인 프레임이다.
TEST(RenderInstanceGroup_PrimitiveMovesWithoutInstances) {
    LineScene bench(3);
    REQUIRE(bench.ready);
    const RenderInstanceTransform moved{LineScene::Id, Mat4d::Translation(Vec3d(0.0, 50.0, 0.0)),
                                        Vec3d(0.0, 50.0, 0.0), false};
    SceneChangeList changes;
    changes.transforms = Span<const RenderInstanceTransform>(&moved, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(!bench.Group().HasMoving() && bench.Group().AllChanged(bench.frame));
    const shader::ShaderFloat4* row = bench.SlotRow(0, 2);
    CHECK(row[render::GpuSceneCurrentPositionFloat4].y == 50.0f);
    CHECK(row[render::GpuScenePreviousPositionFloat4].y == 0.0f);

    // 다음 프레임에 인스턴스만 움직인다. primitive의 이전 값은 지금 값이다.
    GroupUpdate update(bench.allocator, LineScene::Id, GroupValues(3));
    update.Place(2, GroupLocalAt(1.0, 0.0, 0.0));
    REQUIRE(bench.ApplyUpdate(update.View()));
    row = bench.SlotRow(0, 2);
    CHECK(row[render::GpuScenePreviousPositionFloat4].y == 50.0f);
    CHECK(row[render::GpuSceneCurrentMatrixFloat4].w == 1.0f);
    CHECK(row[render::GpuScenePreviousMatrixFloat4].w == 200.0f);
    // 움직이지 않은 자리도 primitive의 이전 값이 바뀌었으므로 다시 올렸다.
    CHECK(bench.SlotRow(0, 0)[render::GpuScenePreviousPositionFloat4].y == 50.0f);
}

TEST(RenderInstanceGroup_CountsContractViolations) {
    LineScene bench(4, 2);
    REQUIRE(bench.ready);
    SystemAllocator& allocator = bench.allocator;
    RenderInstanceGroup group(allocator);
    REQUIRE(group.Reserve(
        AllSlots(LineScene::Id, GroupValues(4, 2), MakeLinePayload(allocator, 4, 1.0, 2))));
    (void)group.Apply(
        AllSlots(LineScene::Id, GroupValues(4, 2), MakeLinePayload(allocator, 4, 1.0, 2)), 1);

    const float nan = platform::PlatformMath::QuietNaN<float>();
    const float two[] = {1.0f, 2.0f};
    const auto expect = [&](const char* reason, const RenderInstanceGroupUpdate& update) {
        REQUIRE(group.Reserve(update));
        const char* found = group.Violation(update, 2);
        CHECK(found != nullptr && strcmp(found, reason) == 0);
        // 장면은 세고 버린다.
        const uint64 before = bench.scene.ContractViolations();
        REQUIRE(bench.ApplyUpdate(update));
        CHECK(bench.scene.ContractViolations() == before + 1);
        CHECK(bench.Group().SlotCount() == 4 && bench.Group().LiveCount() == 4);
        CHECK(CurrentX(bench.Group(), 1) == 100.0f && bench.Group().CustomData(1)[0] == 10.0f);
    };
    const auto slots = [&](uint32 slotCount, auto&& fill) {
        GroupUpdate update(allocator, LineScene::Id, GroupValues(slotCount, 2));
        fill(update);
        return update;
    };

    GroupUpdate distance(allocator, LineScene::Id, GroupValues(4, 2));
    distance.values.fadeEndDistance = nan;
    expect("a draw distance is not finite", distance.View());

    constexpr const char* TransformReason =
        "a transform slot is out of range, listed twice or also emptied";
    GroupUpdate outside =
        slots(4, [](GroupUpdate& update) { update.Place(4, GroupLocalAt(0.0, 0.0, 0.0)); });
    expect(TransformReason, outside.View());
    GroupUpdate twice = slots(4, [](GroupUpdate& update) {
        update.Place(1, GroupLocalAt(0.0, 0.0, 0.0));
        update.Place(1, GroupLocalAt(0.0, 0.0, 0.0));
    });
    expect(TransformReason, twice.View());
    GroupUpdate both = slots(4, [](GroupUpdate& update) {
        update.Place(1, GroupLocalAt(0.0, 0.0, 0.0));
        GroupUpdate::Push(update.emptied, 1u);
    });
    expect(TransformReason, both.View());

    constexpr const char* EmptiedReason = "an emptied slot is out of range or listed twice";
    GroupUpdate emptiedOutside =
        slots(4, [](GroupUpdate& update) { GroupUpdate::Push(update.emptied, 9u); });
    expect(EmptiedReason, emptiedOutside.View());
    GroupUpdate emptiedTwice = slots(4, [](GroupUpdate& update) {
        GroupUpdate::Push(update.emptied, 2u);
        GroupUpdate::Push(update.emptied, 2u);
    });
    expect(EmptiedReason, emptiedTwice.View());

    constexpr const char* RandomReason = "a random slot is out of range, listed twice or empty";
    GroupUpdate randomOutside = slots(4, [](GroupUpdate& update) {
        GroupUpdate::Push(update.randomSlots, 4u);
        GroupUpdate::Push(update.randoms, 0.0f);
    });
    expect(RandomReason, randomOutside.View());
    // 갱신 뒤 비는 자리에는 값을 줄 수 없다.
    GroupUpdate randomEmptied = slots(4, [](GroupUpdate& update) {
        GroupUpdate::Push(update.emptied, 1u);
        GroupUpdate::Push(update.randomSlots, 1u);
        GroupUpdate::Push(update.randoms, 0.0f);
    });
    expect(RandomReason, randomEmptied.View());
    GroupUpdate randomNan = slots(4, [&](GroupUpdate& update) {
        GroupUpdate::Push(update.randomSlots, 1u);
        GroupUpdate::Push(update.randoms, nan);
    });
    expect("a random value is not finite", randomNan.View());

    constexpr const char* CustomReason =
        "a custom data slot is out of range, listed twice or empty";
    GroupUpdate customTwice = slots(4, [&](GroupUpdate& update) {
        update.Custom(3, two);
        update.Custom(3, two);
    });
    expect(CustomReason, customTwice.View());
    GroupUpdate customEmpty = slots(6, [&](GroupUpdate& update) { update.Custom(5, two); });
    expect(CustomReason, customEmpty.View());

    GroupUpdate matrix =
        slots(4, [&](GroupUpdate& update) { update.Place(1, GroupLocalAt(nan, 0.0, 0.0)); });
    expect("an instance transform is not finite", matrix.View());
    GroupUpdate noReset =
        slots(5, [](GroupUpdate& update) { update.Place(4, GroupLocalAt(0.0, 0.0, 0.0)); });
    expect("a slot that was empty has no Reset flag", noReset.View());
    constexpr const char* GenerationReason = "an instance has generation 0";
    GroupUpdate noGeneration =
        slots(4, [](GroupUpdate& update) { update.Place(1, GroupLocalAt(0.0, 0.0, 0.0), 0, 0); });
    expect(GenerationReason, noGeneration.View());

    constexpr const char* LayoutReason =
        "the slot count fell or the custom data count changed without every slot";
    GroupUpdate fewer = slots(3, [](GroupUpdate&) {});
    expect(LayoutReason, fewer.View());
    GroupUpdate otherCustom(allocator, LineScene::Id, GroupValues(4, 3));
    expect(LayoutReason, otherCustom.View());
    GroupUpdate sizes = slots(4, [](GroupUpdate& update) {
        update.Place(1, GroupLocalAt(0.0, 0.0, 0.0));
        update.generations.Clear();
    });
    expect("a value array does not match its slot array", sizes.View());

    // 모든 자리를 보내는 갱신이다.
    RenderInstanceGroupUpdate mixed =
        AllSlots(LineScene::Id, GroupValues(4, 2), MakeLinePayload(allocator, 4, 1.0, 2));
    const uint32 one[] = {1};
    mixed.emptied = one;
    expect("an update with every slot also lists slots", mixed);
    expect("an array of every slot does not match the slot count",
           AllSlots(LineScene::Id, GroupValues(5, 2), MakeLinePayload(allocator, 4, 1.0, 2)));
    expect("an array of every slot does not match the slot count",
           AllSlots(LineScene::Id, GroupValues(4, 2), MakeLinePayload(allocator, 4, 1.0, 1)));
    expect("a slot that was empty has no Reset flag",
           AllSlots(LineScene::Id, GroupValues(5, 2), MakeLinePayload(allocator, 5, 1.0, 2), 0));
    SharedPtr<RenderInstancePayload> infinite = MakeLinePayload(allocator, 4, 1.0, 2);
    infinite->transforms[2] = GroupLocalAt(nan, 0.0, 0.0);
    expect("an instance transform is not finite",
           AllSlots(LineScene::Id, GroupValues(4, 2), Move(infinite)));
    SharedPtr<RenderInstancePayload> randoms = MakeLinePayload(allocator, 4, 1.0, 2);
    randoms->randoms[2] = nan;
    expect("a random value is not finite",
           AllSlots(LineScene::Id, GroupValues(4, 2), Move(randoms)));

    RenderInstanceGroupUpdate unnumbered =
        AllSlots(LineScene::Id, GroupValues(4, 2), MakeLinePayload(allocator, 4, 1.0, 2));
    unnumbered.allGeneration = 0;
    expect(GenerationReason, unnumbered);

    // 빈 자리의 값은 뜻이 없으므로 유한하지 않아도 된다.
    SharedPtr<RenderInstancePayload> hole = MakeLinePayload(allocator, 4, 1.0, 2);
    hole->transforms[2] = GroupLocalAt(nan, 0.0, 0.0);
    GroupUpdate::Push(hole->occupied, uint64{0b1011});
    REQUIRE(bench.ApplyUpdate(AllSlots(LineScene::Id, GroupValues(4, 2), Move(hole))));
    CHECK(bench.Group().LiveCount() == 3 && !bench.Group().IsOccupied(2));
}

// 묶음이 아닌 인스턴스, 죽은 인스턴스, 한 프레임의 두 번째 갱신이다.
TEST(RenderInstanceGroup_RejectsWrongTargets) {
    LineScene bench(4);
    REQUIRE(bench.ready);
    const render::RenderInstanceAdd mesh{
        GroupId(1), bench.Desc(Mat4d::Identity(), render::RenderInstanceKind::StaticMesh)};
    SceneChangeList adds;
    adds.adds = Span<const render::RenderInstanceAdd>(&mesh, 1);
    REQUIRE(bench.Apply(adds));
    CHECK(bench.scene.InstanceGroup(1) == nullptr && bench.scene.HasInstances(1));

    GroupUpdate toMesh(bench.allocator, GroupId(1), GroupValues(1));
    REQUIRE(bench.ApplyUpdate(toMesh.View()));
    CHECK(bench.scene.ContractViolations() == 1);
    GroupUpdate toDead(bench.allocator, GroupId(0, 7), GroupValues(1));
    REQUIRE(bench.ApplyUpdate(toDead.View()));
    CHECK(bench.scene.ContractViolations() == 2);

    GroupUpdate first(bench.allocator, LineScene::Id, GroupValues(4));
    first.Place(0, GroupLocalAt(5.0, 0.0, 0.0));
    GroupUpdate second(bench.allocator, LineScene::Id, GroupValues(4));
    second.Place(0, GroupLocalAt(9.0, 0.0, 0.0));
    const RenderInstanceGroupUpdate both[] = {first.View(), second.View()};
    SceneChangeList changes;
    changes.instanceGroupUpdates = both;
    REQUIRE(bench.Apply(changes));
    CHECK(bench.scene.ContractViolations() == 3 && CurrentX(bench.Group(), 0) == 5.0f);
}

// 비운 자리는 남고 당기지 않는다. 인스턴스가 없는 묶음은 살아 있지만 보이지 않는다.
TEST(RenderInstanceGroup_EmptiesSlots) {
    LineScene bench(130);
    REQUIRE(bench.ready);
    CHECK(bench.Group().ChunkCount() == 3 && bench.Group().OccupiedMask(2) == 0b11);
    GroupUpdate update(bench.allocator, LineScene::Id, GroupValues(130));
    for (uint32 slot = 0; slot < 129; ++slot) {
        GroupUpdate::Push(update.emptied, slot);
    }

    REQUIRE(bench.ApplyUpdate(update.View()));
    CHECK(bench.Group().SlotCount() == 130 && bench.Group().LiveCount() == 1);
    CHECK(bench.Group().OccupiedMask(0) == 0 && bench.Group().OccupiedMask(2) == 0b10);
    // 남은 인스턴스 하나의 상자다.
    CHECK(bench.Group().RelativeBounds().origin == Vec3d(12901.0, 2.0, 3.0));
    CHECK(bench.scene.HasInstances(0));

    GroupUpdate last(bench.allocator, LineScene::Id, GroupValues(130));
    GroupUpdate::Push(last.emptied, 129u);
    REQUIRE(bench.ApplyUpdate(last.View()));
    CHECK(bench.scene.InstanceGroup(0) != nullptr && !bench.scene.HasInstances(0));
    CHECK(bench.Group().RelativeBounds().boxExtent == Vec3d(0.0, 0.0, 0.0));

    // 이미 빈 자리를 비우는 것은 어긋난 것이 아니다.
    GroupUpdate again(bench.allocator, LineScene::Id, GroupValues(130));
    GroupUpdate::Push(again.emptied, 0u);
    REQUIRE(bench.ApplyUpdate(again.View()));
    CHECK(bench.scene.ContractViolations() == 0);
}

// 갱신이 없는 묶음은 자리가 0개다. 행을 다시 쓰면 앞 묶음의 자리가 남지 않는다.
TEST(RenderInstanceGroup_NewGroupStartsEmpty) {
    LineScene bench(40);
    REQUIRE(bench.ready);
    const RenderInstanceId removes[] = {LineScene::Id};
    const render::RenderInstanceAdd adds[] = {{GroupId(0, 2), bench.Desc(Mat4d::Identity())}};
    SceneChangeList changes;
    changes.removes = removes;
    changes.adds = adds;
    REQUIRE(bench.Apply(changes));
    REQUIRE(bench.scene.InstanceGroup(0) != nullptr);
    CHECK(bench.Group().SlotCount() == 0 && !bench.scene.HasInstances(0));
    CHECK(bench.gpu.GroupRowsOf(0).count == 0);

    const RenderInstanceId second[] = {GroupId(0, 2)};
    SceneChangeList removal;
    removal.removes = second;
    REQUIRE(bench.Apply(removal));
    CHECK(bench.scene.InstanceGroup(0) == nullptr);
}

// random과 custom data만 바뀐 갱신은 그리는 모양을 바꾸지 않는다(그림자 캐시가 남는다).
TEST(RenderInstanceGroup_ShapeFrameFollowsShape) {
    LineScene bench(4, 1);
    REQUIRE(bench.ready);
    const uint64 shape = bench.scene.ShapeFrame(0);
    GroupUpdate values(bench.allocator, LineScene::Id, GroupValues(4, 1));
    const float one[] = {1.0f};
    values.Custom(0, one);
    GroupUpdate::Push(values.randomSlots, 1u);
    GroupUpdate::Push(values.randoms, 0.5f);
    REQUIRE(bench.ApplyUpdate(values.View()));
    CHECK(bench.scene.ShapeFrame(0) == shape && bench.scene.DirtyRows().Size() == 1);

    GroupUpdate moved(bench.allocator, LineScene::Id, GroupValues(4, 1));
    moved.Place(0, GroupLocalAt(1.0, 0.0, 0.0));
    REQUIRE(bench.ApplyUpdate(moved.View()));
    CHECK(bench.scene.ShapeFrame(0) == bench.frame);
}

// 모양이 바뀐 자리는 옛 행렬과 함께 한 번씩만 나오고, 값만 받은 자리는 따로 나온다. 다음 프레임에는
// 남지 않는다.
TEST(RenderInstanceGroup_ShapeChangesKeepTheOldTransforms) {
    LineScene bench(100, 1);
    REQUIRE(bench.ready);
    GroupUpdate update(bench.allocator, LineScene::Id, GroupValues(100, 1));
    update.Place(10, GroupLocalAt(5.0, 0.0, 0.0));
    GroupUpdate::Push(update.emptied, 20u);
    const float one[] = {1.0f};
    update.Custom(30, one);
    REQUIRE(bench.ApplyUpdate(update.View()));
    REQUIRE(!bench.Group().AllChanged(bench.frame));
    const auto changes = bench.Group().ShapeChanges(bench.frame);
    REQUIRE(changes.Size() == 2);
    bool moved = false;
    bool emptied = false;
    for (const RenderInstanceGroup::ShapeChange& change : changes) {
        moved |= change.slot == 10 && change.wasOccupied && change.old.columns[0][3] == 1000.0f;
        emptied |= change.slot == 20 && change.wasOccupied && change.old.columns[0][3] == 2000.0f;
    }

    CHECK(moved && emptied && !bench.Group().IsOccupied(20));
    const Span<const uint32> values = bench.Group().ValueSlots(bench.frame);
    REQUIRE(values.Size() == 1);
    CHECK(values[0] == 30);

    // 빈 자리를 다시 채우면 옛 모양이 없다.
    GroupUpdate refill(bench.allocator, LineScene::Id, GroupValues(100, 1));
    refill.Spawn(20, GroupLocalAt(7.0, 0.0, 0.0), 0.5f, 2);
    REQUIRE(bench.ApplyUpdate(refill.View()));
    REQUIRE(bench.Group().ShapeChanges(bench.frame).Size() == 1);
    CHECK(bench.Group().ShapeChanges(bench.frame)[0].slot == 20);
    CHECK(!bench.Group().ShapeChanges(bench.frame)[0].wasOccupied);

    // 앞 프레임에 움직인 자리는 GPU 항목만 다시 올린다. 모양이 바뀐 것은 아니다.
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(bench.Group().ShapeChanges(bench.frame).IsEmpty());
    CHECK(bench.Group().ValueSlots(bench.frame).IsEmpty());
}

// 묶음 전체의 모양(변환, 플래그)이 바뀐 프레임과 자리만 바뀐 프레임을 가린다.
TEST(RenderInstanceGroup_RowShapeFrameIgnoresSlots) {
    LineScene bench(4);
    REQUIRE(bench.ready);
    REQUIRE(bench.Apply(SceneChangeList{}));
    const uint64 before = bench.Group().RowShapeFrame();
    CHECK(before < bench.frame);
    GroupUpdate update(bench.allocator, LineScene::Id, GroupValues(4));
    update.Place(1, GroupLocalAt(5.0, 0.0, 0.0));
    REQUIRE(bench.ApplyUpdate(update.View()));
    CHECK(bench.Group().RowShapeFrame() == before);
    CHECK(bench.scene.ShapeFrame(0) == bench.frame);

    RenderInstanceTransform transform;
    transform.id = LineScene::Id;
    transform.localToWorld = Mat4d::Translation(Vec3d(0.0, 0.0, 50.0));
    SceneChangeList changes;
    changes.transforms = Span<const RenderInstanceTransform>(&transform, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(bench.Group().RowShapeFrame() == bench.frame);
}

// chunk 상자의 면은 float에서 바깥으로 반올림하므로 손으로 구한 값과 조금 다르다.
bool IsNear(const Vec3d& actual, const Vec3d& expected) noexcept {
    return (actual - expected).Length() < 1e-3;
}

// 상자는 직교화한 행렬로 구한다. shear가 있는 묶음의 상자가 그리는 메시를 담는지는 무작위 모형
// 시험(GpuSceneGroupModelTests)이 보고, 여기서는 값 하나를 손으로 구한다.
TEST(RenderInstanceGroup_BoundsFollowPrimitive) {
    LineScene bench(2);
    REQUIRE(bench.ready);
    // 메시 상자는 중심 (1, 2, 3), 반 크기 (10, 20, 30)이고 자리는 X 0과 100이다.
    CHECK(IsNear(bench.Group().RelativeBounds().origin, Vec3d(51.0, 2.0, 3.0)));
    CHECK(IsNear(bench.Group().RelativeBounds().boxExtent, Vec3d(60.0, 20.0, 30.0)));
    CHECK(IsNear(bench.Group().LocalBounds().center, Vec3d(51.0, 2.0, 3.0)));

    // 평행 이동은 상대 상자를 바꾸지 않고, scale은 바꾼다.
    RenderInstanceTransform moved{LineScene::Id, Mat4d::Translation(Vec3d(1e6, 0.0, 0.0)),
                                  Vec3d(1e6, 0.0, 0.0), true};
    SceneChangeList changes;
    changes.transforms = Span<const RenderInstanceTransform>(&moved, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(IsNear(bench.Group().RelativeBounds().origin, Vec3d(51.0, 2.0, 3.0)));
    CHECK(IsNear(bench.scene.WorldBounds(0).origin, Vec3d(1e6 + 51.0, 2.0, 3.0)));
    moved.localToWorld = Mat4d::Scale(Vec3d(2.0, 2.0, 2.0));
    REQUIRE(bench.Apply(changes));
    CHECK(IsNear(bench.Group().RelativeBounds().boxExtent, Vec3d(120.0, 40.0, 60.0)));
    // primitive local 상자는 그대로다.
    CHECK(IsNear(bench.Group().LocalBounds().extent, Vec3d(60.0, 20.0, 30.0)));
}

// chunk의 가장 큰 반지름은 그리는 크기를 따르고, 큰 인스턴스가 사라지면 줄어든다.
TEST(RenderInstanceGroup_ChunksKnowTheirLargestInstance) {
    LineScene bench(70);
    REQUIRE(bench.ready);
    // 메시 구의 반지름은 상자에서 얻은 √1400 = 37.417로 준다.
    const auto isNear = [](float value, double expected) noexcept {
        return value >= expected && value < expected * 1.00001;
    };
    const double plain = math::Sqrt(1400.0);
    CHECK(isNear(bench.Group().Chunk(0).largestRadius, plain));
    CHECK(isNear(bench.Group().Chunk(1).largestRadius, plain));

    GroupUpdate larger(bench.allocator, LineScene::Id, GroupValues(70));
    larger.Place(66, renderer_test::GroupLocal(Mat4d::Scale(Vec3d(3.0, 3.0, 3.0))));
    REQUIRE(bench.ApplyUpdate(larger.View()));
    CHECK(isNear(bench.Group().Chunk(0).largestRadius, plain));
    CHECK(isNear(bench.Group().Chunk(1).largestRadius, 3.0 * plain));

    RenderInstanceTransform scaled{LineScene::Id, Mat4d::Scale(Vec3d(2.0, 2.0, 2.0)), Vec3d{}};
    SceneChangeList changes;
    changes.transforms = Span<const RenderInstanceTransform>(&scaled, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(isNear(bench.Group().Chunk(1).largestRadius, 6.0 * plain));

    GroupUpdate emptied(bench.allocator, LineScene::Id, GroupValues(70));
    GroupUpdate::Push(emptied.emptied, 66u);
    REQUIRE(bench.ApplyUpdate(emptied.View()));
    CHECK(isNear(bench.Group().Chunk(1).largestRadius, 2.0 * plain));
}

// 용량 확보가 어디에서 실패해도 묶음은 그대로이고, 성공한 뒤의 적용은 할당하지 않는다.
TEST(RenderInstanceGroup_ReserveFailureKeepsTheGroup) {
    SystemAllocator system;
    test::NFailAllocator failing(system);
    RenderInstanceGroup group(failing);
    const RenderInstanceGroupUpdate first =
        AllSlots(LineScene::Id, GroupValues(10, 2), MakeLinePayload(system, 10, 100.0, 2));
    REQUIRE(group.Reserve(first));
    REQUIRE(group.Violation(first, 1) == nullptr);
    (void)group.Apply(first, 1);

    GroupUpdate grow(system, LineScene::Id, GroupValues(500, 2));
    for (uint32 slot = 10; slot < 500; ++slot) {
        grow.Spawn(slot, GroupLocalAt(100.0 * slot, 0.0, 0.0));
    }

    bool succeeded = false;
    for (uint32 attempt = 1; attempt < 64 && !succeeded; ++attempt) {
        failing.FailOnAttempt(attempt);
        succeeded = group.Reserve(grow.View()).IsOk();
        CHECK(group.SlotCount() == 10 && group.LiveCount() == 10);
        CHECK(CurrentX(group, 9) == 900.0f && group.CustomData(9)[1] == 91.0f);
    }

    REQUIRE(succeeded);
    // 확보한 뒤에는 할당이 모두 실패해도 된다.
    failing.FailOnAttempt(1);
    REQUIRE(group.Violation(grow.View(), 2) == nullptr);
    (void)group.Apply(grow.View(), 2);
    CHECK(group.SlotCount() == 500 && group.LiveCount() == 500);
    CHECK(CurrentX(group, 499) == 49900.0f);
}

// 인스턴스가 다른 것으로 바뀐 것과 옮기기만 한 것을 가른다. 가상 그림자의 Static은 옮긴 것만 보지
// 않는다.
TEST(RenderInstanceGroup_ChangesTellMembersFromMoves) {
    SystemAllocator heap;
    const RenderInstanceGroupValues values = GroupValues(8);
    RenderInstanceGroup group(heap);
    const RenderInstanceGroupUpdate first =
        AllSlots(LineScene::Id, values, MakeLinePayload(heap, 8, 100.0));
    REQUIRE(group.Reserve(first));
    (void)group.Apply(first, 1);
    const auto apply = [&](GroupUpdate& update, uint64 frame) noexcept {
        CHECK(group.Reserve(update.View()) && group.Violation(update.View(), frame) == nullptr);
        return group.Apply(update.View(), frame);
    };
    const auto next = [&]() noexcept { return GroupUpdate(heap, LineScene::Id, values); };

    GroupUpdate moved = next();
    moved.Place(3, GroupLocalAt(0.0, 500.0, 0.0));
    const RenderInstanceGroup::Changes move = apply(moved, 2);
    CHECK(move.shape && !move.members);

    GroupUpdate replaced = next();
    replaced.Spawn(3, GroupLocalAt(0.0, 500.0, 0.0), 0.0f, 2);
    const RenderInstanceGroup::Changes replace = apply(replaced, 3);
    CHECK(replace.shape && replace.members);

    GroupUpdate removed = next();
    GroupUpdate::Push(removed.emptied, 3u);
    CHECK(apply(removed, 4).members);
    GroupUpdate added = next();
    added.Spawn(3, GroupLocalAt(0.0, 0.0, 0.0), 0.0f, 3);
    CHECK(apply(added, 5).members);
}

// 장면은 새 인스턴스의 용량을 잡은 뒤 묶음을 비우고 갱신을 적용한다. 비워도 잡은 용량이 남는다.
TEST(RenderInstanceGroup_ResetKeepsTheReservedSpace) {
    SystemAllocator system;
    test::NFailAllocator failing(system);
    RenderInstanceGroup group(failing);
    RenderInstanceGroupValues values = GroupValues(10, 2);
    values.lodSelection = render::RenderInstanceLodSelection::Instance;
    const RenderInstanceGroupUpdate update =
        AllSlots(LineScene::Id, values, MakeLinePayload(system, 10, 100.0, 2));
    REQUIRE(group.Reserve(update));
    group.Reset();
    failing.FailOnAttempt(1);
    REQUIRE(group.Violation(update, 1) == nullptr);
    (void)group.Apply(update, 1);
    CHECK(failing.Attempts() == 0);
    CHECK(group.SlotCount() == 10 && group.LiveCount() == 10);
}

} // namespace render_instance_group_tests_file
