#pragma once

#include <Base/Types.h>
#include <Core/Result.h>

// Sparks 스크립트 trace 채널 script와 그 형의 등록·배치다(Docs/Design/ScriptRuntime/16-EI3g.ko.md
// 20.6절 g3 — SL 11절). ScriptRuntime 모듈 Startup이 실행 중인 호스트 세션에 올리므로 보통은 부를
// 일이 없다. 호스트 밖에서 만든 세션(시험·도구)에 올릴 때 쓴다. 채널이 켜져 있으면 runtime이
// 프레임 경계(BeginFrame)에서 VM 관찰을 둬서 실행
// 조각(Script.Begin·Script.End)·fault(Script.Fault)· 건너뜀(Script.Skip)과 함수 이름
// 정의(Script.Function)를 쓴다. 켜고 끈 효과는 다음 프레임부터다.
//
// 사용 예:
//   TraceSession session;
//   session.Start(settings);
//   RegisterScriptTraceTypes(session);
//   session.SetChannelEnabled(StringView(ScriptTraceLayout::ChannelName), true);
//   ...                                  // World 프레임(runtime.BeginFrame)이 기록한다
//   UnregisterScriptTraceTypes(session);
namespace rocks {

class TraceSession;

// runtime 하나가 이름을 주는 함수 수 상한이다(SL 11절). 넘은 함수의 기록은 함수 번호 0(이름
// 없음)이고 카운터 script.functions.unnamed가 센다.
inline constexpr uint32 MaxScriptTraceFunctions = 16384;

// Script.End outcome 칸의 호출 오류 값이다(그 밖의 값은 sparks::VmOutcome).
inline constexpr uint8 ScriptTraceCallError = 0xff;

// 기록 고정부 배치다(little-endian). 모든 기록은 runtime 번호(process 안 runtime마다 1부터)를
// 싣는다 — 여러 runtime의 함수 번호가 겹치지 않게 (runtime, function)으로 이름을 찾는다. 함수
// 번호 0은 이름 없음이다. instance는 VM instance handle(엔진 객체 handle 값 — 없으면 0)이다.
struct ScriptTraceLayout {
    static constexpr const char* ChannelName = "script";

    // Script.Function(정의 — trace 세션마다 그 함수의 첫 기록 앞에 한 번): u32 runtime |
    // u32 function, 가변: name(String "모듈 경로:함수 이름" — 경로 없는 모듈은 함수 이름만).
    static constexpr const char* FunctionType = "Script.Function";
    static constexpr usize FunctionRuntimeOffset = 0;
    static constexpr usize FunctionIdOffset = 4;
    static constexpr usize FunctionFixedBytes = 8;

    // Script.Begin(실행 조각 시작 — 새 실행·재개): u64 tick | u32 runtime | u32 function(바닥
    // frame 함수) | u64 instance.
    static constexpr const char* BeginType = "Script.Begin";
    static constexpr usize BeginTickOffset = 0;
    static constexpr usize BeginRuntimeOffset = 8;
    static constexpr usize BeginFunctionOffset = 12;
    static constexpr usize BeginInstanceOffset = 16;
    static constexpr usize BeginFixedBytes = 24;

    // Script.End(조각 끝 — 같은 스레드의 앞 Script.Begin과 짝): u64 tick | u32 runtime |
    // u8 outcome(VmOutcome 또는 ScriptTraceCallError) | u64 steps(실행한 명령 수).
    static constexpr const char* EndType = "Script.End";
    static constexpr usize EndTickOffset = 0;
    static constexpr usize EndRuntimeOffset = 8;
    static constexpr usize EndOutcomeOffset = 12;
    static constexpr usize EndStepsOffset = 13;
    static constexpr usize EndFixedBytes = 21;

    // Script.Fault(fault 기록마다): u64 tick | u32 runtime | u32 function(fault 난 함수) |
    // u64 instance | u8 kind(VmFaultKind) | u32 address(함수 안 명령 주소).
    static constexpr const char* FaultType = "Script.Fault";
    static constexpr usize FaultTickOffset = 0;
    static constexpr usize FaultRuntimeOffset = 8;
    static constexpr usize FaultFunctionOffset = 12;
    static constexpr usize FaultInstanceOffset = 16;
    static constexpr usize FaultKindOffset = 24;
    static constexpr usize FaultAddressOffset = 25;
    static constexpr usize FaultFixedBytes = 29;

    // Script.Skip(건너뛴 실행): u64 tick | u32 runtime | u32 function(건너뛴 함수 — 격리는 0) |
    // u64 instance | u8 reason(sparks::VmTraceSkip).
    static constexpr const char* SkipType = "Script.Skip";
    static constexpr usize SkipTickOffset = 0;
    static constexpr usize SkipRuntimeOffset = 8;
    static constexpr usize SkipFunctionOffset = 12;
    static constexpr usize SkipInstanceOffset = 16;
    static constexpr usize SkipReasonOffset = 24;
    static constexpr usize SkipFixedBytes = 25;
};

// 채널·형을 session에 올린다(세션이 실행 중일 때). 오류: 세션의 등록 오류(이미 있음
// AlreadyExists, 실행 중 아님 등 — 실패하면 올린 것을 되돌린다).
ROCKS_SCRIPTRUNTIME_API Result<void> RegisterScriptTraceTypes(TraceSession& session) noexcept;

// 올린 형·채널을 내린다. 오류: 세션의 해제 오류(없음 NotFound 등).
ROCKS_SCRIPTRUNTIME_API Result<void> UnregisterScriptTraceTypes(TraceSession& session) noexcept;

} // namespace rocks
