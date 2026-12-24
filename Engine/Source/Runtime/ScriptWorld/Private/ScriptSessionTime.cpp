#include "ScriptSessionTime.h"

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Time/GameClock.h>
#include <Platform/Memory.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptWorld/ScriptSession.h>
#include <SparksVm/VmHost.h>
#include <World/World.h>
#include <World/WorldSettingsValues.h>
#include "ScriptWorldLog.h"

// script session의 내장 시간 지원 구현이다(Docs/Design/ScriptRuntime/22-EI5e.ko.md 26.2절
// e-D3·D4, 시간 배율은 26.6절 w6-D4).
namespace rocks::detail {

namespace {

// 시간 문맥의 멤버다(언어 함수 묶음 값).
enum class TimeMember : uint8 {
    Delta,
    FixedDelta,
    UiDelta,
    GameSeconds,
    Frame,
    Dilation,
    SetDilation
};

// 언어 함수 하나의 이름·서술자다(수신자 없음 — e-D2).
struct TimeFunction {
    StringView name;
    StringView descriptor;
    TimeMember member;
};

constexpr StringView TimeRealDescriptor = ">f64";
constexpr StringView TimeFrameDescriptor = ">i64";
constexpr StringView TimeSetDilationDescriptor = "f64>f64";

constexpr TimeFunction TimeFunctions[] = {
    {"Time.Delta", TimeRealDescriptor, TimeMember::Delta},
    {"Time.FixedDelta", TimeRealDescriptor, TimeMember::FixedDelta},
    {"Time.UiDelta", TimeRealDescriptor, TimeMember::UiDelta},
    {"Time.GameSeconds", TimeRealDescriptor, TimeMember::GameSeconds},
    {"Time.Frame", TimeFrameDescriptor, TimeMember::Frame},
    {"Time.Dilation", TimeRealDescriptor, TimeMember::Dilation},
    {"Time.SetDilation", TimeSetDilationDescriptor, TimeMember::SetDilation},
};

constexpr usize TimeFunctionCount = sizeof(TimeFunctions) / sizeof(TimeFunctions[0]);

Result<uint64> BindTimeFunction(void*, StringView name, StringView descriptor, TypeId,
                                StringBuilderBase& reason) noexcept {
    for (usize at = 0; at < TimeFunctionCount; ++at) {
        const TimeFunction& function = TimeFunctions[at];
        if (function.name != name) {
            continue;
        }

        if (descriptor != function.descriptor) {
            reason.AppendFormat("descriptor '{}' does not match the host signature '{}'",
                                descriptor, function.descriptor);
            return Result<uint64>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<uint64>::Success(at);
    }

    reason.Append("the script session has no time function with this name");
    return Result<uint64>::Failure(ErrorCode::NotFound);
}

// `Time.SetDilation(value)`이다(w6-D4): World::SetTimeDilation으로 자르고 적용한 배율을 창 0번에
// 쓴다. 요청과 다르게 잘렸으면 UE SetGlobalTimeDilation처럼 Warning을 남긴다.
sparks::VmFaultKind SetTimeDilation(World& world, sparks::VmHostCall& call) noexcept {
    const double requested = platform::BitCast<double>(call.Scalars()[0]);
    // 지금 스크립트 값으로는 오지 않는다(VM 실수 산술은 NaN에서 NonFinite, 필드 쓰기는 NaN을
    // 거부한다). 앞으로 NaN을 내는 값 원천이 생겨도 배율을 바꾸지 않고 fault로 끝낸다.
    if (math::IsNaN(requested)) {
        Log::Error(LogScriptWorld,
                   "Time.SetDilation was called with NaN; the game clock scale stays {Scale}",
                   world.Clock().TimeScale());
        return sparks::VmFaultKind::NonFinite;
    }

    auto applied = world.SetTimeDilation(requested);
    if (!applied) {
        Log::Error(LogScriptWorld,
                   "Time.SetDilation could not set the game clock scale to {Value}: {Error}",
                   requested, ErrorCodeName(applied.Error()));
        return sparks::VmFaultKind::ContractViolation;
    }

    if (applied.Value() != requested) {
        const WorldSettingsValues& values = world.SettingsValues();
        Log::Warning(
            LogScriptWorld,
            "Time.SetDilation clamped {Requested} to {Applied} (WorldSettings range [{Min}, "
            "{Max}], clock limit {Limit})",
            requested, applied.Value(), values.minGlobalTimeDilation, values.maxGlobalTimeDilation,
            GameClock::MaxTimeScale);
    }

    call.Scalars()[0] = platform::BitCast<uint64>(applied.Value());
    return sparks::VmFaultKind::None;
}

// 묶인 World 시계의 값이다(e-D4 표). World가 없으면 계약 위반이다(스크립트는 World 단계 안에서만
// 돈다).
sparks::VmFaultKind CallTimeFunction(void* context, uint64 value,
                                     sparks::VmHostCall& call) noexcept {
    if (value >= TimeFunctionCount || call.Scalars().Size() < 1) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 맞췄다 — 계약 위반
    }

    const TimeFunction& function = TimeFunctions[value];
    World* world = static_cast<ScriptSession*>(context)->SettingsWorld();
    if (world == nullptr) {
        Log::Error(LogScriptWorld, "{Function} was called while the script session has no World",
                   function.name);
        return sparks::VmFaultKind::ContractViolation;
    }

    const StepPlan& step = world->LastStep();
    switch (function.member) {
    case TimeMember::Delta:
        call.Scalars()[0] = platform::BitCast<uint64>(step.deltaSeconds);
        return sparks::VmFaultKind::None;
    case TimeMember::FixedDelta:
        call.Scalars()[0] = platform::BitCast<uint64>(world->Clock().Policy().fixedStepSeconds);
        return sparks::VmFaultKind::None;
    case TimeMember::UiDelta:
        call.Scalars()[0] = platform::BitCast<uint64>(step.unscaledDeltaSeconds);
        return sparks::VmFaultKind::None;
    case TimeMember::GameSeconds:
        call.Scalars()[0] = platform::BitCast<uint64>(world->Clock().GameTimeSeconds());
        return sparks::VmFaultKind::None;
    case TimeMember::Frame:
        call.Scalars()[0] = platform::BitCast<uint64>(static_cast<int64>(step.frameIndex));
        return sparks::VmFaultKind::None;
    case TimeMember::Dilation:
        call.Scalars()[0] = platform::BitCast<uint64>(world->Clock().TimeScale());
        return sparks::VmFaultKind::None;
    case TimeMember::SetDilation:
        return SetTimeDilation(*world, call);
    }

    return sparks::VmFaultKind::ContractViolation;
}

} // namespace

Result<void> InstallTimeSupport(ScriptRuntime& runtime, ScriptSession& session) noexcept {
    for (const TimeFunction& function : TimeFunctions) {
        const ScriptLanguageFunction entry{function.name, &session, &BindTimeFunction,
                                           &CallTimeFunction, ScriptAccess::World};
        if (auto registered = runtime.RegisterLanguageFunction(entry); !registered) {
            return registered;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::detail
