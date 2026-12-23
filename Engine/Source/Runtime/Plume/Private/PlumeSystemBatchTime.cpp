#include "PlumeTickMath.h"

#include <Core/Math/MathUtility.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeSimulationHost.h>
#include <Plume/PlumeSystemBatch.h>

// 묶음 시간이다(Docs/Design/Plume/08-Simulation/08.20-Pu5fTimeAndDeterminism.ko.md 8.20.2절 —
// UE FNiagaraSystemSimulation::Tick_GameThread·MultiTick_GameThread·Tick_GameThread_Internal
// 앞부분).

namespace rocks {

namespace {

// UE FMath::Clamp(X, Min, Max) = X < Min ? Min : (X < Max ? X : Max).
float TimeClamp(float value, float minimum, float maximum) noexcept {
    if (value < minimum) {
        return minimum;
    }

    return value < maximum ? value : maximum;
}

// UE "1.0f * (i + 1) / Ticks": float 곱 뒤 float 나눗셈이다.
float TimeStepFraction(int32 number, int32 count) noexcept {
    return 1.0f * static_cast<float>(number + 1) / static_cast<float>(count);
}

} // namespace

Result<void> PlumeSystemBatch::Tick(const PlumeBatchTickArgs& args) noexcept {
    if (!PlumeBatchTickArgsValid(args)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 알림 안 Tick은 막는다(8.17.6절 — 알림은 Tick이 상태를 다 바꾼 뒤다). 호스트 묶음은 호스트가
    // 다른 묶음을 도는 동안(그 알림 안) 따로 돌 수 없다(한 프레임 두 번 돎). solo 묶음은 호스트
    // ManualTick·전진만 돌린다(UE solo 시뮬레이션은 컴포넌트 tick이 돌린다 — 8.20.3절). 이 묶음
    // 프레임 도중(tile 재설정 warmup의 처리기)이나 전진이 쥔 동안에도 막는다(한 프레임이 겹친다).
    // 호스트의 열린 프레임(BeginFrame–EndFrame) 동안에는 무리 tick만 돌린다(8.22.2절).
    if (dispatching_ || home_ != nullptr || frameDepth_ > 0 || advancing_ > 0 ||
        (host_ != nullptr && (host_->ticking_ || host_->frameOpen_) &&
         host_->tickingBatch_ != this)) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    TickInternal(args);
    return Result<void>::Success();
}

void PlumeSystemBatch::TickInternal(const PlumeBatchTickArgs& args) noexcept {
    const float deltaTime = args.deltaTime;
    if (!fixedTick_.HasValue()) {
        TickStepInfo step;
        step.engineDeltaTime = deltaTime;
        step.systemDeltaTime = deltaTime;
        step.number = 0;
        step.count = 1;
        step.fraction = 1.0f;
        TickStep(args, step);
        return;
    }

    // 고정 틱(UE Tick_GameThread): 0 이하면 UE 컴포넌트처럼 tick하지 않는다(시간·누적 그대로).
    const float fixed = fixedTick_.Value();
    if (fixed <= 0.0f) {
        return;
    }

    const float budget = plume_tick::UeFmod(fixedTickAge_, fixed) + deltaTime;
    const int32 floored = plume_tick::FloorToIntSaturate(budget / fixed);
    const int32 ticks = floored < args.maxTickSubsteps ? floored : args.maxTickSubsteps;
    for (int32 index = 0; index < ticks; ++index) {
        TickStepInfo step;
        step.engineDeltaTime = deltaTime;
        step.systemDeltaTime = fixed;
        step.number = index;
        step.count = ticks;
        step.fraction = TimeStepFraction(index, ticks);
        TickStep(args, step);
    }

    fixedTickAge_ += deltaTime;
}

bool PlumeSystemBatch::MultiTickInternal(const PlumeBatchTickArgs& args, int32 ticks,
                                         float deltaPerTick, float maxSimTime,
                                         const PlumeTimeSource& timeSource) noexcept {
    // UE MultiTick_GameThread: 엔진 dt = ticks × dt(float), step마다 internal(고정 틱 budget을
    // 지나지 않는다 — 고정 틱 F ≤ 0이어도 돈다), 고정 틱이면 누적 += dt, 끝 시각 ≥면 멈춘다.
    const float engineDeltaTime = static_cast<float>(ticks) * deltaPerTick;
    const bool useMaxSimTime = maxSimTime > 0.0f;
    const double endTime =
        useMaxSimTime ? PlumeReadTime(timeSource) + static_cast<double>(maxSimTime) : 0.0;
    int32 number = -1;
    for (int32 index = 0; index < ticks; ++index) {
        number = index;
        TickStepInfo step;
        step.engineDeltaTime = engineDeltaTime;
        step.systemDeltaTime = deltaPerTick;
        step.number = index;
        step.count = ticks;
        step.fraction = TimeStepFraction(index, ticks);
        TickStep(args, step);
        if (fixedTick_.HasValue()) {
            fixedTickAge_ += deltaPerTick;
        }

        if (useMaxSimTime && PlumeReadTime(timeSource) >= endTime) {
            break;
        }
    }

    return number != ticks - 1;
}

void PlumeSystemBatch::TickStep(const PlumeBatchTickArgs& args, const TickStepInfo& step) noexcept {
    // UE Tick_GameThread_Internal 앞부분: 빈 묶음(Paused만 있어도) → 건너뛰기 → clamp.
    if (disabled_ || running_.Size() + pending_.Size() == 0) {
        return;
    }

    float deltaTime = step.systemDeltaTime;
    if (args.skipTickDeltaTime > 0.0f && deltaTime <= args.skipTickDeltaTime) {
        return;
    }

    TickStepInfo current = step;
    // clamp 조건은 시스템 고정 틱이다(MultiTick의 고정 tick 정보가 아니다). 비율은 덮어쓴다(엔진
    // dt 0이면 0/0 = NaN — UE와 같다, PUD148).
    if (HasMaxDeltaTime(args) && !fixedTick_.HasValue()) {
        deltaTime = TimeClamp(deltaTime, 0.0f, args.maxDeltaTimePerTick);
        current.systemDeltaTime = deltaTime;
        current.fraction = deltaTime / step.engineDeltaTime;
    }

    PlumeBatchTickArgs stepArgs = args;
    stepArgs.deltaTime = deltaTime;
    stepArgs.worldDeltaTime = step.engineDeltaTime;
    step_ = current;
    TickFrame(stepArgs);
    // UE는 substep마다 동기 finalize라 완료 알림도 step마다 난다(이미 알림 중이면 바깥 반복이
    // 이어서 알린다 — 8.20.3절).
    DispatchNotifications();
}

const Optional<float>& PlumeSystemBatch::FixedTick() const noexcept {
    return fixedTick_;
}

uint32 PlumeSystemBatch::TickGroup() const noexcept {
    return tickGroup_;
}

bool PlumeSystemBatch::HasMaxDeltaTime(const PlumeBatchTickArgs& args) const noexcept {
    return args.limitDeltaTime && hasEnabledEmitter_;
}

} // namespace rocks
