#include "PlumeTickMath.h"

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Plume/PlumeAgeDriver.h>
#include <Plume/PlumeSimulationHost.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>

// 컴포넌트 나이 갱신이다(UE UNiagaraComponent::TickComponent 나이 분기 — Docs/Design/Plume/
// 08-Simulation/08.20-Pu5fTimeAndDeterminism.ko.md 8.20.4절).

namespace rocks {

namespace {

// UE UE_KINDA_SMALL_NUMBER: DesiredAge가 이보다 작은 차는 무시한다.
constexpr float AgeKindaSmallNumber = 1.0e-4f;
// UE DesiredAgeNoSeek의 MaxForwardFrames·한 번 최대 step 수다.
constexpr float AgeNoSeekMaxForwardSteps = 5.0f;
constexpr float AgeNoSeekMaxTickSteps = 2.0f;

bool AgeDriverValid(const PlumeAgeDriver& driver, float deltaTime) noexcept {
    return math::IsFinite(deltaTime) && deltaTime >= 0.0f && math::IsFinite(driver.desiredAge) &&
           math::IsFinite(driver.lastHandledDesiredAge) && math::IsFinite(driver.timeDilation) &&
           driver.timeDilation >= 0.0f && math::IsFinite(driver.seekDelta) &&
           driver.seekDelta > 0.0f && math::IsFinite(driver.maxSimTime);
}

} // namespace

Result<void> PlumeTickAgeDriver(PlumeSimulationHost& host, PlumeSystemInstance& instance,
                                PlumeAgeDriver& driver, float deltaTime) noexcept {
    return host.TickAgeDriver(instance, driver, deltaTime);
}

Result<void> PlumeSimulationHost::TickAgeDriver(PlumeSystemInstance& instance,
                                                PlumeAgeDriver& driver, float deltaTime) noexcept {
    // 인자 → 문맥 → 고정 틱 0 이하·완료(성공) → solo 차례다(8.20.4절).
    if (!AgeDriverValid(driver, deltaTime)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!Owns(instance) || Busy() || instance.removed_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    const Optional<float> fixedTick = instance.batch_->FixedTick();
    if ((fixedTick.HasValue() && fixedTick.Value() <= 0.0f) || instance.IsComplete()) {
        return Result<void>::Success();
    }

    if (!instance.IsSolo()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (driver.mode == PlumeAgeUpdateMode::TickDeltaTime) {
        // 시간 배율은 이 방식에만 곱한다(UE와 같다).
        return ManualTick(instance, deltaTime * driver.timeDilation);
    }

    // 재설정(warmup)·tick 처리기가 인스턴스를 지워도 이 함수 끝까지 남게 붙잡는다.
    ++instance.pinned_;
    Result<void> result = driver.mode == PlumeAgeUpdateMode::DesiredAge
                              ? TickDesiredAge(instance, driver, fixedTick)
                              : TickDesiredAgeNoSeek(instance, driver, fixedTick);
    --instance.pinned_;
    if (instance.removed_) {
        instance.batch_->DestroyRemovedInstances();
    }

    return result;
}

Result<void> PlumeSimulationHost::TickDesiredAge(PlumeSystemInstance& instance,
                                                 PlumeAgeDriver& driver,
                                                 const Optional<float>& fixedTick) noexcept {
    const float clampedDesired = driver.desiredAge > 0.0f ? driver.desiredAge : 0.0f;
    float ageDiff = clampedDesired - instance.Age();
    driver.seeking = false;
    if (!(math::Abs(ageDiff) >= AgeKindaSmallNumber)) {
        return Result<void>::Success();
    }

    if (ageDiff < 0.0f) {
        if (auto reset = instance.Activate(PlumeResetMode::ResetAll); !reset) {
            return reset;
        }

        if (instance.removed_) {
            return Result<void>::Success();
        }

        // 다시 재는 차는 Max가 없다(원하는 나이가 음수면 음수 — UE와 같다).
        ageDiff = driver.desiredAge - instance.Age();
    }

    const bool fixed = fixedTick.HasValue();
    const float tickDelta = fixed ? fixedTick.Value() : driver.seekDelta;
    if (driver.lockDesiredAgeDeltaTimeToSeekDelta || ageDiff > tickDelta) {
        const int32 ticks = plume_tick::FloorToIntSaturate(ageDiff / tickDelta);
        auto stopped = MultiTick(instance, ticks, tickDelta, driver.maxSimTime);
        if (!stopped) {
            return Result<void>::Failure(stopped.Error());
        }

        driver.seeking = stopped.Value();
        return Result<void>::Success();
    }

    if (!fixed || ageDiff >= tickDelta) {
        // 음수 차는 0으로 tick한다(PUD151 — UE 최대 dt clamp가 0으로 만드는 것과 같다).
        return ManualTick(instance, ageDiff > 0.0f ? ageDiff : 0.0f);
    }

    return Result<void>::Success();
}

Result<void> PlumeSimulationHost::TickDesiredAgeNoSeek(PlumeSystemInstance& instance,
                                                       PlumeAgeDriver& driver,
                                                       const Optional<float>& fixedTick) noexcept {
    const float ageDiff = driver.desiredAge - driver.lastHandledDesiredAge;
    const float tickDelta = fixedTick.HasValue() ? fixedTick.Value() : driver.seekDelta;
    bool restart = false;
    float tickTime = 0.0f;
    bool tick = false;
    if (ageDiff < 0.0f) {
        // 작은 음수 차는 무시한다(UE와 같다).
        if (math::Abs(ageDiff) >= tickDelta) {
            restart = true;
            tickTime = tickDelta;
            tick = true;
        }
    } else if (ageDiff < AgeNoSeekMaxForwardSteps * tickDelta) {
        const float maxStep = AgeNoSeekMaxTickSteps * tickDelta;
        tickTime = ageDiff < maxStep ? ageDiff : maxStep;
        tick = true;
    } else {
        restart = true;
        tickTime = tickDelta;
        tick = true;
    }

    if (restart) {
        if (auto reset = instance.Activate(PlumeResetMode::ResetAll); !reset) {
            return reset;
        }
    }

    if (tick && !instance.removed_) {
        if (auto ticked = ManualTick(instance, tickTime); !ticked) {
            return ticked;
        }
    }

    driver.lastHandledDesiredAge = driver.desiredAge;
    return Result<void>::Success();
}

} // namespace rocks
