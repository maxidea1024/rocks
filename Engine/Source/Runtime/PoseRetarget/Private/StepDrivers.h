#pragma once

#include <Base/Types.h>
#include <Core/Assert.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <PoseRetarget/RetargetDrivenSettings.h>
#include <PoseRetarget/RetargetFrame.h>
#include <PoseRetarget/RetargetLodLimit.h>
#include <PoseRetarget/RetargetRunInfo.h>
#include <PoseRetarget/RetargetStepDrivers.h>
#include <PoseRetarget/RetargetStepWork.h>

// 연결한 step과 목표 step의 작업 메모리와 매 프레임 바뀌는 칸을 다룬다(Docs/Design/PoseRetarget
// 5.2절). Entry는 lodLimit, step, drivers가 있는 것이다.
namespace rocks::retarget_detail {

// 오류: OutOfMemory.
template <class Entry>
Result<UniquePtr<RetargetStepWork>> CreateStepWork(const Entry& entry,
                                                   Allocator& allocator) noexcept {
    using Made = Result<UniquePtr<RetargetStepWork>>;
    auto work = entry.step->CreateWork(allocator);
    if (!work) {
        return work;
    }

    ROCKS_ASSERT(work.Value().Get() != nullptr);
    const RetargetStepDrivers* const drivers = entry.drivers.Get();
    if (drivers == nullptr || drivers->fields.IsEmpty()) {
        return work;
    }

    auto driven = entry.step->CreateDrivenSettings(allocator);
    if (!driven) {
        return Made::Failure(driven.Error());
    }

    ROCKS_ASSERT(driven.Value().Get() != nullptr);
    if (auto connected = driven.Value()->Connect(drivers->fields.View()); !connected) {
        return Made::Failure(connected.Error());
    }

    work.Value()->SetDrivenSettings(Move(driven.Value()));
    return work;
}

// 이번 프레임에 step을 돌리는지다. 돌리면 이어진 칸에 이번 값을 쓴다. 시간이 흐르는 프레임에 쉬면
// 기억을 지운다. 쉬는 동안의 움직임을 보지 못했으므로, 다시 돌 때는 새로 시작한다.
template <class Entry>
bool PrepareStepWork(const Entry& entry, RetargetFrame& frame, RetargetStepWork& work) noexcept {
    const RetargetStepDrivers* const drivers = entry.drivers.Get();
    bool isEnabled = !IsPastLodLimit(frame.lod, entry.lodLimit);
    if (isEnabled && drivers != nullptr && drivers->enabled.IsDriven()) {
        const Optional<double> value =
            drivers->enabled.Read(frame.curves, frame.gameValues, frame.missingGameValue);
        isEnabled = value.HasValue() ? IsRetargetDrivenTrue(value.Value()) : drivers->isEnabled;
    }

    if (!isEnabled) {
        if (frame.deltaSeconds > 0.0) {
            work.Forget();
        }

        return false;
    }

    if (RetargetDrivenSettings* const driven = work.DrivenSettings(); driven != nullptr) {
        driven->Update(frame.curves, frame.gameValues, frame.missingGameValue);
    }

    return true;
}

// PrepareStepWork가 거짓을 준 까닭이다.
constexpr RetargetRunInfo::RestReason RestReasonOf(uint32 lod, int32 lodLimit) noexcept {
    return IsPastLodLimit(lod, lodLimit) ? RetargetRunInfo::RestReason::PastLod
                                         : RetargetRunInfo::RestReason::TurnedOff;
}

} // namespace rocks::retarget_detail
