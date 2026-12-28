// 등록한 자리를 묶음으로 모으는 AnimationBudgetGroups의 시험이다(Docs/Design/AnimationBudget
// 2.1절).
#include "../Private/AnimationBudgetGroups.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

namespace rocks::test {
namespace animation_budget_gather_tests_file {

constexpr uint32 None = AnimationBudgetSlot::None;

ObjectHandle FakeHandle(uint32 index) noexcept {
    ObjectHandle handle;
    handle.registry = 1;
    handle.slot = index;
    handle.generation = 1;
    return handle;
}

struct Groups {
    uint32 Add() noexcept {
        auto slot = groups.Add(FakeHandle(++added));
        CHECK(slot);
        groups.Slot(slot.Value()).canTick = true;
        groups.Slot(slot.Value()).member.presence = AnimationBudgetPresence::OnScreen;
        return slot.Value();
    }

    SystemAllocator allocator;
    AnimationBudgetGroups groups{allocator};
    uint32 added = 0;
};

// 비어 있는 가장 작은 번호를 쓴다. 빈 자리도 다시 쓴다.
TEST(AnimationBudgetGather_ReusesSlotsAndOffsets) {
    Groups rig;
    AnimationBudgetGroups& groups = rig.groups;
    constexpr uint32 Count = 130;
    for (uint32 index = 0; index < Count; ++index) {
        const uint32 slot = rig.Add();
        CHECK(slot == index);
        groups.Join(slot, slot);
        CHECK(groups.EntryOf(slot)->frameOffset == index);
    }

    groups.Remove(70);
    groups.Remove(3);
    CHECK(groups.Entries().Size() == Count - 2 && !groups.IsUsed(3) && !groups.IsUsed(70));
    // 옮긴 묶음의 자리와 번호가 그대로다.
    for (uint32 index = 0; index < Count; ++index) {
        if (groups.IsUsed(index)) {
            CHECK(groups.EntryOf(index)->frameOffset == index);
        }
    }

    const uint32 first = rig.Add();
    const uint32 second = rig.Add();
    CHECK(first == 3 && second == 70 && groups.SlotCount() == Count);
    CHECK(groups.EntryOf(first) == nullptr);
    groups.Join(second, second);
    CHECK(groups.EntryOf(second)->frameOffset == 3);
    groups.Join(first, first);
    CHECK(groups.EntryOf(first)->frameOffset == 70);
}

// 따르는 것은 이끄는 것의 묶음에 들고, 자기 묶음은 없앤다.
TEST(AnimationBudgetGather_JoinsAndLeavesGroups) {
    Groups rig;
    AnimationBudgetGroups& groups = rig.groups;
    const uint32 follower = rig.Add();
    const uint32 leader = rig.Add();
    groups.Slot(follower).member.priority.significance = 4.0f;
    groups.Slot(leader).member.priority.significance = 1.0f;
    groups.BeginGather();
    groups.Join(follower, follower);
    groups.Join(leader, leader);
    groups.GatherMembers();
    CHECK(groups.Entries().Size() == 2);
    CHECK(groups.EntryOf(leader)->priority.significance == 1.0f);

    groups.BeginGather();
    groups.Join(follower, leader);
    groups.Join(leader, leader);
    groups.GatherMembers();
    CHECK(groups.Entries().Size() == 1 && groups.EntryOf(follower) == groups.EntryOf(leader));
    CHECK(groups.EntryOf(leader)->priority.significance == 4.0f);
    CHECK(groups.EntryOf(leader)->presence == AnimationBudgetPresence::OnScreen);

    // 이끄는 것이 Tick하지 않으면 묶음이 빠진다.
    groups.Slot(leader).canTick = false;
    groups.BeginGather();
    groups.GatherMembers();
    CHECK(groups.EntryOf(leader)->presence == AnimationBudgetPresence::Absent);

    // 배분에 넣지 않는 것은 묶음이 없다.
    groups.Join(follower, None);
    CHECK(groups.EntryOf(follower) == nullptr && groups.Entries().Size() == 1);

    // 이끄는 것을 먼저 지워도 남은 것을 모을 수 있다.
    groups.Join(follower, leader);
    groups.Remove(leader);
    groups.BeginGather();
    groups.GatherMembers();
    CHECK(groups.EntryOf(follower) == nullptr && groups.Entries().IsEmpty());
}

// 묶음을 모두 없애도 등록은 남고 번호는 처음부터 다시 쓴다.
TEST(AnimationBudgetGather_ClearKeepsRegistrations) {
    Groups rig;
    AnimationBudgetGroups& groups = rig.groups;
    for (uint32 index = 0; index < 5; ++index) {
        const uint32 slot = rig.Add();
        groups.Join(slot, slot);
    }

    groups.ClearEntries();
    CHECK(groups.Entries().IsEmpty() && groups.SlotCount() == 5 && groups.IsUsed(4));
    CHECK(groups.EntryOf(4) == nullptr);
    groups.Join(4, 4);
    CHECK(groups.EntryOf(4)->frameOffset == 0);
}

// 어느 할당이 실패해도 앞의 것이 그대로다.
TEST(AnimationBudgetGather_AddFailuresChangeNothing) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    AnimationBudgetGroups groups(failing);
    uint32 failures = 0;
    for (uint32 index = 0; index < 70; ++index) {
        for (uint64 attempt = 1;; ++attempt) {
            failing.FailOnAttempt(attempt);
            auto slot = groups.Add(FakeHandle(index + 1));
            failing.DisableFailure();
            if (slot) {
                CHECK(slot.Value() == index);
                groups.Join(index, index);
                break;
            }

            ++failures;
            REQUIRE(attempt < 8);
            CHECK(slot.Error() == ErrorCode::OutOfMemory && groups.SlotCount() == index);
        }
    }

    CHECK(failures >= 4 && groups.Entries().Size() == 70);
    CHECK(groups.EntryOf(69)->frameOffset == 69);
}

} // namespace animation_budget_gather_tests_file
} // namespace rocks::test
