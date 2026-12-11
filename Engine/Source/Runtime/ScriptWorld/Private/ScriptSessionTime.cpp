#include "ScriptSessionTime.h"

#include <Core/Error.h>
#include <Core/Time/GameClock.h>
#include <Platform/Memory.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptWorld/ScriptSession.h>
#include <SparksVm/VmHost.h>
#include <World/World.h>
#include "ScriptWorldLog.h"

// script session의 내장 시간 지원 구현이다(Docs/Design/ScriptRuntime/22-EI5e.ko.md 26.2절
// e-D3·D4).
namespace rocks::detail {

namespace {

// 시간 문맥의 멤버다(언어 함수 묶음 값).
enum class TimeMember : uint8 {
    Delta,
    FixedDelta,
    UiDelta,
    GameSeconds,
    Frame
};

// 언어 함수 하나의 이름·서술자다(수신자 없음 — e-D2).
struct TimeFunction {
    StringView name;
    StringView descriptor;
    TimeMember member;
};

constexpr StringView TimeRealDescriptor = ">f64";
constexpr StringView TimeFrameDescriptor = ">i64";

constexpr TimeFunction TimeFunctions[] = {
    {"Time.Delta", TimeRealDescriptor, TimeMember::Delta},
    {"Time.FixedDelta", TimeRealDescriptor, TimeMember::FixedDelta},
    {"Time.UiDelta", TimeRealDescriptor, TimeMember::UiDelta},
    {"Time.GameSeconds", TimeRealDescriptor, TimeMember::GameSeconds},
    {"Time.Frame", TimeFrameDescriptor, TimeMember::Frame},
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

// 묶인 World 시계의 값이다(e-D4 표). World가 없으면 계약 위반이다(스크립트는 World 단계 안에서만
// 돈다).
sparks::VmFaultKind CallTimeFunction(void* context, uint64 value,
                                     sparks::VmHostCall& call) noexcept {
    if (value >= TimeFunctionCount || call.Scalars().Size() < 1) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 맞췄다 — 계약 위반
    }

    const TimeFunction& function = TimeFunctions[value];
    const World* world = static_cast<ScriptSession*>(context)->SettingsWorld();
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
    }

    return sparks::VmFaultKind::ContractViolation;
}

} // namespace

Result<void> InstallTimeSupport(ScriptRuntime& runtime, ScriptSession& session) noexcept {
    for (const TimeFunction& function : TimeFunctions) {
        const ScriptLanguageFunction entry{function.name, &session, &BindTimeFunction,
                                           &CallTimeFunction};
        if (auto registered = runtime.RegisterLanguageFunction(entry); !registered) {
            return registered;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::detail
