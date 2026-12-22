#include <DedicatedServer/ServerLoop.h>

#include "DedicatedServerLog.h"

#include <Core/Diagnostics/Log.h>
#include <Platform/Clock.h>

namespace rocks {
namespace {

constexpr uint64 LoopSecond = 1'000'000'000;
// 밀린 서버가 tick마다 경고를 쏟지 않게 하는 간격이다.
constexpr uint64 DropReportInterval = 10 * LoopSecond;

} // namespace

void ServerLoop::PlatformClock::Initialize() noexcept {
    if (!sleeper_.Initialize()) {
        Log::Warning(LogDedicatedServer,
                     "The high resolution timer is unavailable; ticks may start late");
    }
}

uint64 ServerLoop::PlatformClock::NowNanoseconds() noexcept {
    return platform::MonotonicNanoseconds();
}

void ServerLoop::PlatformClock::WaitNanoseconds(uint64 nanoseconds) noexcept {
    sleeper_.SleepNanoseconds(nanoseconds);
}

Result<void> ServerLoop::TryInitialize(const ServerLoopDesc& desc) noexcept {
    if (clock_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (desc.tickRate < ServerLoopDesc::MinTickRate ||
        desc.tickRate > ServerLoopDesc::MaxTickRate || desc.maxCatchUpTicks == 0 ||
        desc.maxCatchUpTicks > TimeStepPolicy::MaxSubsteps || desc.isExitRequested == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    desc_ = desc;
    pacer_ = ServerFramePacer(desc.tickRate, desc.maxCatchUpTicks);
    if (desc.clock == nullptr) {
        platformClock_.Initialize();
        clock_ = &platformClock_;
    } else {
        clock_ = desc.clock;
    }

    return Result<void>::Success();
}

void ServerLoop::Configure(EngineConfig& engine, TimeStepPolicy& timeStep) noexcept {
    const double interval = 1.0 / static_cast<double>(desc_.tickRate);
    engine.hooks = this;
    engine.fixedFrameDeltaSeconds = interval;
    timeStep.fixedStepSeconds = interval;
    // 시간 배율이 1이면 frame마다 한 번이다. 상한은 배율을 올렸을 때만 닿는다.
    timeStep.maxSubsteps = desc_.maxCatchUpTicks;
}

void ServerLoop::PumpEvents(Engine& engine) noexcept {
    uint64 now = clock_->NowNanoseconds();
    if (stats_.ticks != 0) {
        FinishTick(now);
    }

    const bool exiting = engine.IsExitRequested() || desc_.isExitRequested();
    if (exiting) {
        // 끝낼 frame은 기다리지 않고 바로 돈다.
        engine.RequestExit();
    } else {
        const ServerFramePlan plan = pacer_.PlanFrame(now);
        if (plan.waitNanoseconds != 0) {
            clock_->WaitNanoseconds(plan.waitNanoseconds);
            now = clock_->NowNanoseconds();
        }

        stats_.droppedTicks += plan.droppedFrames;
        ReportDropped(now, plan.droppedFrames);
    }

    tickStart_ = now;
    MeasureTickRate(now);
    ++stats_.ticks;
}

void ServerLoop::FinishTick(uint64 now) noexcept {
    const uint64 busy = now - tickStart_;
    stats_.lastTickNanoseconds = busy;
    if (busy > stats_.maxTickNanoseconds) {
        stats_.maxTickNanoseconds = busy;
    }

    if (busy > LoopSecond / desc_.tickRate) {
        ++stats_.overrunTicks;
    }
}

void ServerLoop::MeasureTickRate(uint64 now) noexcept {
    if (stats_.ticks == 0) {
        rateWindowStart_ = now;
        rateWindowTicks_ = 0;
        return;
    }

    ++rateWindowTicks_;
    const uint64 elapsed = now - rateWindowStart_;
    if (elapsed >= LoopSecond) {
        stats_.measuredTickRate = static_cast<double>(rateWindowTicks_) *
                                  static_cast<double>(LoopSecond) / static_cast<double>(elapsed);
        rateWindowStart_ = now;
        rateWindowTicks_ = 0;
    }
}

void ServerLoop::ReportDropped(uint64 now, uint64 dropped) noexcept {
    unreportedDrops_ += dropped;
    if (unreportedDrops_ == 0 || (dropReported_ && now - lastDropReport_ < DropReportInterval)) {
        return;
    }

    Log::Warning(LogDedicatedServer,
                 "The server fell behind and dropped {Dropped} ticks; the slowest tick took "
                 "{Milliseconds} ms of {Budget} ms",
                 unreportedDrops_, static_cast<double>(stats_.maxTickNanoseconds) * 1.0e-6,
                 1000.0 / static_cast<double>(desc_.tickRate));
    lastDropReport_ = now;
    unreportedDrops_ = 0;
    dropReported_ = true;
}

} // namespace rocks
