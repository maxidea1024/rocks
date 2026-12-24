#include "../Private/EffectSchedule.h"

#include "../Private/AbilitySystemState.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 효과 일정의 순서다(Docs/Design/Abilities 4.4절).
namespace rocks::test {

namespace effect_schedule_tests_file {

namespace {

using detail::AbilitySystemState;
using detail::EffectSchedule;
using detail::EffectScheduleKind;

struct ScheduleScene {
    uint32 Add(EffectScheduleKind kind, uint64 serial, double time) noexcept {
        const auto slot = schedule.Create(kind, SharedPtr<AbilitySystemState>{}, serial);
        CHECK(slot);
        if (!slot) {
            return EffectSchedule::NoSlot;
        }

        schedule.Start(slot.Value(), time);
        return slot.Value();
    }

    // limit까지 꺼낸 번호가 차례로 serials와 같은지다.
    bool Pops(double limit, std::initializer_list<uint64> serials) noexcept {
        EffectSchedule::Item item;
        bool matched = true;
        for (const uint64 serial : serials) {
            matched = matched && schedule.PopDue(limit, item) && item.serial == serial;
        }

        return matched && !schedule.PopDue(limit, item);
    }

    SystemAllocator system;
    NFailAllocator memory{system};
    EffectSchedule schedule{memory};
};

} // namespace

TEST(EffectSchedule_PopsByTimeThenKindThenOrder) {
    ScheduleScene scene;
    (void)scene.Add(EffectScheduleKind::Timer, 6, 2.0);
    (void)scene.Add(EffectScheduleKind::Expiry, 1, 2.0);
    (void)scene.Add(EffectScheduleKind::Period, 2, 2.0);
    (void)scene.Add(EffectScheduleKind::Expiry, 3, 1.0);
    (void)scene.Add(EffectScheduleKind::Period, 4, 2.0);
    (void)scene.Add(EffectScheduleKind::Period, 5, 3.0);
    CHECK(scene.Pops(0.5, {}));
    CHECK(scene.Pops(2.0, {3, 2, 4, 1, 6}));
    CHECK(scene.schedule.Count() == 1);
    CHECK(scene.Pops(3.0, {5}));
    // 꺼낸 자리는 남아 있다.
    CHECK(scene.schedule.SlotCount() == 6);
}

TEST(EffectSchedule_MovesStopsAndReusesSlots) {
    ScheduleScene scene;
    const uint32 first = scene.Add(EffectScheduleKind::Expiry, 1, 1.0);
    const uint32 second = scene.Add(EffectScheduleKind::Expiry, 2, 2.0);
    const uint32 third = scene.Add(EffectScheduleKind::Expiry, 3, 3.0);
    scene.schedule.Start(first, 4.0);
    CHECK(scene.schedule.TimeOf(first) == 4.0 && scene.schedule.Count() == 3);
    scene.schedule.Stop(second);
    scene.schedule.Stop(second);
    CHECK(scene.schedule.Count() == 2 && scene.schedule.SlotCount() == 3);
    scene.schedule.Destroy(third);
    scene.schedule.Destroy(EffectSchedule::NoSlot);
    CHECK(scene.schedule.SlotCount() == 2);
    CHECK(scene.Add(EffectScheduleKind::Period, 4, 2.5) == third);
    scene.schedule.Start(second, 2.0);
    CHECK(scene.Pops(10.0, {2, 4, 1}));
}

TEST(EffectSchedule_KeepsOrderWithManyItems) {
    ScheduleScene scene;
    constexpr uint32 Count = 200;
    uint32 slots[Count]{};
    for (uint32 index = 0; index < Count; ++index) {
        slots[index] = scene.Add(EffectScheduleKind::Expiry, index, (index * 73) % 101);
    }

    // 셋에 하나는 지우고 하나는 옮긴다.
    uint32 left = Count;
    for (uint32 index = 0; index < Count; ++index) {
        if (index % 3 == 0) {
            scene.schedule.Destroy(slots[index]);
            --left;
        } else if (index % 3 == 1) {
            scene.schedule.Start(slots[index], (index * 31) % 97);
        }
    }

    EffectSchedule::Item item;
    double last = 0.0;
    uint32 popped = 0;
    while (scene.schedule.PopDue(1000.0, item)) {
        const double expected = item.serial % 3 == 1
                                    ? static_cast<double>((item.serial * 31) % 97)
                                    : static_cast<double>((item.serial * 73) % 101);
        CHECK(item.time == expected && item.time >= last);
        last = item.time;
        ++popped;
    }

    CHECK(popped == left);
}

TEST(EffectSchedule_AllocationFailureLeavesItUsable) {
    ScheduleScene scene;
    (void)scene.Add(EffectScheduleKind::Expiry, 1, 1.0);
    usize attempt = 1;
    for (bool finished = false; !finished; ++attempt) {
        scene.memory.FailOnAttempt(attempt);
        // 자리가 늘 때까지 만든다.
        bool failed = false;
        for (uint32 count = 0; count < 64 && !failed; ++count) {
            failed = !scene.schedule.Create(EffectScheduleKind::Period, {}, 2);
        }

        scene.memory.DisableFailure();
        finished = !failed;
    }

    CHECK(attempt > 2);
    CHECK(scene.Pops(1.0, {1}));
}

} // namespace effect_schedule_tests_file

} // namespace rocks::test
