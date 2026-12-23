#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <World/World.h>

// WorldSubsystem Tick 함수(Docs/Design/EngineRuntime 16.8절 ERD195)다. Component 보조 Tick
// 항목(15.6절 ERD148)과 같은 스케줄러에 대상 종류 TickKindSubsystem으로 건다.

namespace rocks {

namespace {

// Subsystem Tick 함수 handle 표의 번호다.
usize SubsystemTickIndex(usize slot, uint8 function) noexcept {
    return slot * SubsystemTickFunctionCount + function;
}

} // namespace

bool World::FindSubsystemSlot(const WorldSubsystem& subsystem, usize& slot) const noexcept {
    for (usize index = 0; index < subsystems_.Count(); ++index) {
        if (subsystems_.At(index) == &subsystem) {
            slot = index;
            return true;
        }
    }

    return false;
}

Result<void> World::RegisterSubsystemTickFunction(WorldSubsystem& subsystem, uint8 function,
                                                  const TickFunctionSettings& settings) noexcept {
    usize slot = 0;
    const bool found = FindSubsystemSlot(subsystem, slot);
    // 고정 스텝 항목은 없다(Component 보조 항목과 같다). 그 밖의 단계는 받는다.
    const bool phaseValid = static_cast<uint32>(settings.phase) < TickPhaseCount &&
                            settings.phase != TickPhase::Physics;
    // 어느 Subsystem의 Initialize 안이든 거절한다: 앞서 초기화한 Subsystem은 이미 목록에 있지만,
    // 뒤 Subsystem이 실패하면 되돌림이 그것을 지운다.
    if (!found || subsystemInitHookDepth_ != 0 || function >= SubsystemTickFunctionCount ||
        !phaseValid || !math::IsFinite(settings.intervalSeconds) ||
        settings.intervalSeconds < 0.0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (state_ != WorldState::Initialized && state_ != WorldState::Playing) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 표는 첫 등록 때 Subsystem 수만큼 잡는다(초기화 뒤 Subsystem 수는 바뀌지 않는다).
    const usize needed = subsystems_.Count() * SubsystemTickFunctionCount;
    if (subsystemTicks_.Size() < needed) {
        if (auto resized = subsystemTicks_.TryResize(needed); !resized) {
            return resized;
        }
    }

    TickHandle& handle = subsystemTicks_[SubsystemTickIndex(slot, function)];
    if (ticks_.IsRegistered(handle)) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    TickRegistration registration;
    registration.target.kind = detail::TickKindSubsystem;
    registration.target.hook = static_cast<uint8>(detail::TickHookFunctionFirst + function);
    registration.target.slot = static_cast<uint32>(slot);
    registration.phase = settings.phase;
    registration.priority = settings.priority;
    registration.intervalSeconds = settings.intervalSeconds;
    registration.tickWhenPaused = settings.tickWhenPaused;
    auto registered = ticks_.Register(registration);
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    handle = registered.Value();
    return Result<void>::Success();
}

Result<void> World::UnregisterSubsystemTickFunction(WorldSubsystem& subsystem,
                                                    uint8 function) noexcept {
    usize slot = 0;
    const bool found = FindSubsystemSlot(subsystem, slot);
    if (!found || function >= SubsystemTickFunctionCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize index = SubsystemTickIndex(slot, function);
    if (index >= subsystemTicks_.Size() || !ticks_.IsRegistered(subsystemTicks_[index])) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto removed = ticks_.Unregister(subsystemTicks_[index]);
    subsystemTicks_[index] = {};
    return removed;
}

Result<void> World::SetSubsystemTickFunctionEnabled(WorldSubsystem& subsystem, uint8 function,
                                                    bool enabled) noexcept {
    usize slot = 0;
    const bool found = FindSubsystemSlot(subsystem, slot);
    if (!found || function >= SubsystemTickFunctionCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize index = SubsystemTickIndex(slot, function);
    if (index >= subsystemTicks_.Size() || !ticks_.IsRegistered(subsystemTicks_[index])) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return ticks_.SetEnabled(subsystemTicks_[index], enabled);
}

bool World::IsSubsystemTickFunctionRegistered(const WorldSubsystem& subsystem,
                                              uint8 function) const noexcept {
    usize slot = 0;
    const bool found = FindSubsystemSlot(subsystem, slot);
    if (!found || function >= SubsystemTickFunctionCount) {
        return false;
    }

    const usize index = SubsystemTickIndex(slot, function);
    return index < subsystemTicks_.Size() && ticks_.IsRegistered(subsystemTicks_[index]);
}

void World::UnregisterSubsystemTickFunctions() noexcept {
    for (TickHandle& handle : subsystemTicks_) {
        if (ticks_.IsRegistered(handle)) {
            auto removed = ticks_.Unregister(handle);
            (void)removed;
        }
    }

    subsystemTicks_.Clear();
}

void World::ExecuteSubsystemTick(const TickTarget& target, const TickContext& context) noexcept {
    // 게임 진행 중에만 돈다(Initialized World의 Tick·EndPlay 뒤). 대상이 파괴된 것이 아니므로
    // skippedTicks에 세지 않는다.
    if (state_ != WorldState::Playing) {
        return;
    }

    WorldSubsystem* subsystem = subsystems_.At(target.slot);
    // 종료가 Deinitialize 전에 항목을 모두 풀므로 등록된 항목의 Subsystem은 늘 있다.
    ROCKS_ASSERT(subsystem != nullptr);
    if (subsystem == nullptr) {
        ++skippedTicks_;
        return;
    }

    subsystem->OnTickFunction(
        *this, static_cast<uint8>(target.hook - detail::TickHookFunctionFirst), context);
}

} // namespace rocks
