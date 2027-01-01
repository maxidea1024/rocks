#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <SparksVm/Bytecode.h>
#include <SparksVm/VmBuffer.h>
#include <SparksVm/VmHost.h>

// Sparks VM의 실행 문맥이다(Docs/Design/SparksVm.ko.md 2–5절, LC5a·LC5b). verifier를 통과한 모듈의
// 함수 하나를 부르고, 결과(반환 값·fault·실행 끝)와 쓴 명령어 수를 돌려준다. 실행 문맥은 bank마다
// 레지스터 stack 하나와 frame stack을 두며, 호출은 Lua 방식 register window다(SparksBytecode
// 4.1절).
//
// 언제 쓰나: 실행 모델(LC6)이 handler·함수를 돌릴 때, 시험·`sparks run`이 최상위 함수를 부를 때.
//
// 사용 예:
//   VmExecution execution(allocator);
//   const uint64 arguments[] = {2, 3};
//   auto called = execution.Call(module, function, Span<const uint64>(arguments, 2), {}, {});
//   if (called && called.Value().outcome == VmOutcome::Returned) {
//       const uint64 sum = execution.ReturnedSlots()[0];
//   }
//
// fault(숫자 검사·예산 — SL 8.3절)는 Result 실패가 아니라 VmCallResult의 결과다. Result 실패는
// 호출자 오류(함수 번호·인자 수)와 할당 실패뿐이다.
//
// 값 버퍼(LC5b): Buf 값은 실행 문맥이 소유하는 참조계수 버퍼다. ledger(LiveBuffers·LiveBytes)는
// 살아 있는 버퍼를 세며, host가 만든 버퍼와 반환 값을 놓으면 0이어야 한다(SparksVm 2.2절 V7).
//
// 수명·스레드: module은 Call 동안 살아 있어야 한다. 한 실행 문맥은 한 스레드에서 쓴다. 다 만든
// 모듈은 여러 실행 문맥이 함께 읽어도 된다.

namespace rocks::sparks {

namespace detail {
class VmLibrary;
} // namespace detail

// 실행 조각 하나의 기본 명령어 예산이다(SL 9.3절).
inline constexpr uint64 DefaultInstructionBudget = 1000000;

// 반대쪽 빌드에만 있는 코드의 자리에 컴파일러가 두는 `FAULT` 번호다(SL 14.7절).
inline constexpr uint32 BytecodeFaultStripped = 5;

// 호출 깊이 상한이다(frame 수 — SL 9.3절).
inline constexpr uint32 MaxCallDepth = 256;

// spawn 범위 중첩 깊이 상한이다(Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.18절 b-D3 — Enable이
// 다시 생성하는 사슬의 native stack 보호). 넘는 VmSession::BeginSpawn은 CapacityExceeded다.
inline constexpr uint32 VmMaxSpawnNesting = 16;

// 실행 중 중첩 진입(VmExecution::CallNested — 동기 호출 CallSync·spawn hook) 수 상한이다
// (ScriptRuntime 43장 33.9절 e10c-D7 — 한 겹마다 Run·host 호출의 native frame이 쌓인다). 넘는
// 진입은 실행하지 않고 BudgetExceeded fault다.
inline constexpr uint32 VmMaxNestedEntries = 32;

// session의 시작 전 떼어 낸 실행 요청(`Launch` — CALLD) 수 상한이다(ScriptRuntime 50장 dl-D4 — 한
// 진입 안의 폭주는 프로그램 오류다). 넘는 CALLD는 BudgetExceeded fault다.
inline constexpr uint32 VmMaxPendingLaunches = 256;

// fault 종류다(SL 8.3절 테이블 + VM의 두 자리).
enum class VmFaultKind : uint8 {
    None,
    IndexOutOfRange,
    IntegerOverflow,
    DivideByZero,
    NonFinite,
    BudgetExceeded,
    CascadeLimit,
    AssertFailed,
    ContractViolation,
    // `FAULT 1`: 도달하지 않는 경로(SparksBytecode 3.1a절)다. verifier를 통과한 컴파일러 출력에서는
    // 나오지 않는다 — 나오면 엔진 버그로 보고한다(SL 8.4절 "실행").
    Unreachable,
    // `FAULT 2`: `on Awake`·`on Enable`·`on Start` 안의 `try` 실패(SD43 — 그 hook의 fault).
    HookTryFailed,
    // `FAULT 5`: 이 빌드에서 뺀 코드에 도달했다(SparksLanguage 14.7절 — 권한 규칙에서는 도달할 수
    // 없으므로 엔진 구현의 오류다).
    StrippedCode,
    // 시계가 멈춘 session(VmSession::SetClockStopped)에서 기다리거나 실행을 떼어 냈다.
    ClockStopped,
    // 에디터 버튼이 부른 코드가 되돌릴 수 없는 것을 바꾸려 했다(host — ScriptRuntime 55장 13b-D6).
    EditRefused
};

ROCKS_SPARKSVM_API const char* VmFaultKindName(VmFaultKind kind) noexcept;

// 호출 하나의 끝 모양이다.
enum class VmOutcome : uint8 {
    Returned, // RET — 값은 ReturnedSlots
    Faulted,  // fault — VmCallResult::fault
    Ended,    // ENDEXEC — Result가 아닌 함수·handler의 `try` 실패(fault가 아니다, SL 8.4절)
    Suspended // AWAIT — 실행이 session에 정지했다(SparksRuntime 2.4절 — wait·suspension)
};

// 대기 handle의 마커다(SparksRuntime 2.4절): 위 두 bit가 01이다(bit 62만 선다). host 객체 handle은
// 두 bit를 쓰지 않고, bit 63이 선 값은 host 값 공간이다(ScriptRuntime host 값 — 로드 요청 등,
// ScriptRuntime 25장 29.5절 a1-D9). VM은 IsVmWaitHandle로만 가른다.
inline constexpr uint64 VmWaitTag = uint64(1) << 62;
inline constexpr uint64 VmWaitTagMask = uint64(3) << 62;

// value가 session 대기 handle인지다(아니면 host 값 — 객체 handle·host 값·로드 요청).
constexpr bool IsVmWaitHandle(uint64 value) noexcept {
    return (value & VmWaitTagMask) == VmWaitTag;
}

// fault의 자리다. address는 함수 안 명령 주소, location은 그 명령의 원문 위치(디버그 정보가 없으면
// 0:0)다.
struct VmFault {
    VmFaultKind kind = VmFaultKind::None;
    const VmLinkedModule* module =
        nullptr; // function·location이 속한 모듈(다른 모듈 함수일 수 있다)
    uint32 function = NoBytecodeIndex;
    uint32 address = NoBytecodeIndex;
    BytecodeLocation location;
    // 표준 복제 컨테이너 필드의 원소 수 상한을 넘긴 쓰기의 BudgetExceeded만 채운다: 필드
    // 참조(module의 refs 번호)와 그 상한(`MaxCount:` — ScriptRuntime 56장 7b-D31).
    uint32 limitedField = NoBytecodeIndex;
    uint32 elementLimit = 0;
};

// 예산이다(SparksVm 4절). instructions는 이 호출이 실행할 수 있는 명령 수(EXTRA 단어는 세지
// 않는다), callDepth는 frame 수 상한, memoryBytes는 이 실행 문맥에 살아 있는 버퍼의 논리 byte
// 상한이다(host가 만든 버퍼 포함 — 넘기는 할당이 BudgetExceeded).
struct VmLimits {
    uint64 instructions = DefaultInstructionBudget;
    uint32 callDepth = MaxCallDepth;
    uint64 memoryBytes = DefaultMemoryBudget;
    // `Random`의 결정적 생성기 씨앗이다(SparksVm 6a절 — instance·session 씨앗은 LC6).
    // session 없이 도는 실행(상수 평가·단독 시험)의 Random seed다. session 안 실행은 instance마다
    // host가 준 seed를 쓴다(VmHost::RandomSeed).
    uint64 randomSeed = 0;
};

// Sparks `Error` case다(SL 03.08 표준 API — 엔진 닫힌 enum, case는 끝에만 더한다).
enum class VmScriptError : uint64 {
    NotFound,
    InvalidArgument,
    LoadFailed,
    SpawnFailed,
    NotAuthority,
    AlreadyTraveling,
    ModuleUnloading,
    Unsupported,
    Busy,
    Failed
};

// `Error` case의 스크립트 이름이다("NotFound"). 없는 값이면 비었다.
ROCKS_SPARKSVM_API StringView VmScriptErrorName(VmScriptError error) noexcept;

// Result의 실패 코드다(`Error` case + 1 — 0은 성공, VM `ERR`·`TRY`·`ENDEXEC`와 같은 규칙).
constexpr uint64 VmErrorResultCode(uint64 errorCase) noexcept {
    return errorCase + 1;
}

constexpr uint64 VmErrorResultCode(VmScriptError error) noexcept {
    return VmErrorResultCode(static_cast<uint64>(error));
}

struct VmCallResult {
    VmOutcome outcome = VmOutcome::Returned;
    VmFault fault;        // Faulted일 때
    uint64 errorCode = 0; // Ended일 때: ENDEXEC.S의 오류 코드(`Error` case 번호 + 1)
    uint64 steps =
        0;           // 실행한 명령 수(fault를 낸 명령은 세지만 예산 초과로 막힌 명령은 세지 않는다)
    uint64 wait = 0; // Suspended일 때: 기다리는 대기 handle
    uint32 suspension = NoBytecodeIndex; // Suspended일 때: session의 정지 실행 번호
    // 격리·Tick 중지로 돌리지 않았다(SparksRuntime 2.6절 — outcome은 Returned, 0 steps, 반환 값
    // 없음).
    bool skipped = false;
};

class VmDebugger;
class VmSession;

// Text 버퍼의 host 값을 놓는 hook이다(ScriptRuntime 23.2절 b-D5). context는
// VmExecution::SetHostValueHooks에 준 값이고 value는 NewText에 준 host 값이다. 버퍼가 0 참조로
// 풀릴 때 한 번 부른다. 실패하지 않고, VM을 다시 부르지 않는다(해제 중이다).
using VmHostValueRelease = void (*)(void* context, uint64 value) noexcept;

// 두 Text 버퍼의 host 값이 같은 값인지 보는 hook이다(ScriptRuntime 23.11절 — 값 같음은 Changed와
// 초기값 캡처의 결정성 검사가 쓴다). left·right는 NewText에 준 서로 다른 host 값이다. 할당하지
// 않고, VM을 다시 부르지 않는다.
using VmHostValueSame = bool (*)(void* context, uint64 left, uint64 right) noexcept;

class ROCKS_SPARKSVM_API VmExecution final {
public:
    explicit VmExecution(Allocator& allocator) noexcept;
    // 남은 버퍼(반환 값 포함)를 모두 놓는다. host가 아직 놓지 않은 자기 버퍼는 호출자 버그다(Fatal
    // 대신 ledger로 보인다 — 소멸은 실패할 수 없다).
    ~VmExecution() noexcept;
    VmExecution(const VmExecution&) = delete;
    VmExecution& operator=(const VmExecution&) = delete;

    // module의 function을 부른다. scalars·refs·buffers는 그 bank의 매개변수 slot(함수 테이블
    // parameters — this 포함, 선언 순)이다. Scalar 인자는 정규형이어야 한다(정수는 그 타입 범위의
    // 부호·0 확장, bool은 0·1, float32는 float 값의 double, 유한한 실수 — 검사는 LC5d host 경계가
    // 매개변수 종류로 한다). 실행은 결정적 부동소수점 환경 안에서
    // 한다(platform::RunWithDeterministicFloatingPoint). buffers는 빌려 준다(호출이 참조를 더하고
    // host의 참조는 그대로다 — null은 null 값). module은 verifier를 통과해야
    // 한다(ReadBytecodeFile·VerifyBytecode — 통과하지 않은 모듈은 정의되지 않은 동작). 이전 호출의
    // 반환 버퍼는 먼저 놓는다. 실패: function이 범위 밖이거나 인자 slot 수가 다르거나 import를 아직
    // 풀지 않았으면(LinkImports) InvalidArgument, stack·버퍼 할당 실패는 OutOfMemory(그때 실행
    // 중이던 버퍼는 모두 놓는다).
    Result<VmCallResult> Call(const VmLinkedModule& linked, uint32 function,
                              Span<const uint64> scalars, Span<const uint64> refs,
                              Span<VmBuffer* const> buffers,
                              const VmLimits& limits = VmLimits()) noexcept;

    // 마지막 Call이 Returned일 때 돌려준 Scalar·Ref 값 slot이다(함수 테이블 returnBank의 원시 값,
    // returnSlots 개 — Buf 반환이면 비어 있다). 다음 Call 전까지 유효하다.
    Span<const uint64> ReturnedSlots() const noexcept {
        return returned_.View();
    }

    // 마지막 Call이 Returned일 때 돌려준 Buf 값이다(Buf 반환이 아니면 비어 있다). 실행 문맥이 다음
    // Call·ReleaseReturned까지 소유한다.
    Span<VmBuffer* const> ReturnedBuffers() const noexcept {
        return returnedBuffers_.View();
    }

    // 반환된 Buf 값을 놓는다.
    void ReleaseReturned() noexcept;

    // host의 문자열 값을 만든다(참조 하나 — host가 Release로 놓는다). ledger가 센다. 예산은 보지
    // 않는다(host 입력이다). 실패: 단일 버퍼 상한을 넘으면 CapacityExceeded, 할당 실패는
    // OutOfMemory.
    Result<VmBuffer*> NewString(StringView text) noexcept;

    // host의 컨테이너 값(Array·Map·Set·NetArray)을 만든다(참조 하나 — host가 Release로 놓는다).
    // marker는 원소 배치(EncodeContainerMarker — Array·Set은 값 자리, Map은 값과 key), elements는
    // 원소마다 slot 묶음(Map은 key slot 뒤 값 slot)을 이은 것이다. Buf slot의 버퍼는 빌려
    // 준다(컨테이너가 참조를 더한다 — null은 null 값). ledger가 세고 예산은 보지 않는다(host
    // 입력이다). 실패: 종류가 컨테이너가 아니거나 배치·slot 수가 맞지 않거나 Map·Set에 같은 key가
    // 둘이면 InvalidArgument, 단일 버퍼 상한을 넘으면 CapacityExceeded, 할당 실패는 OutOfMemory.
    // 원소 값의 정규형은 Call의 Scalar 인자와 같은 호출자 책임이다.
    //
    // NetArray의 배치와 원소는 Array와 같게 넘긴다(ID는 넘기지 않는다). previous는 바꿀 필드의 지금
    // 값이다(NetArray 아니면 null). 자리가 같은 원소는 그 ID를 물려받고 늘어난 원소는 새 ID를
    // 받는다. null이면 1부터 매긴다.
    //   auto made = execution.NewContainer(VmBufferKind::NetArray, marker, values, current);
    Result<VmBuffer*> NewContainer(VmBufferKind kind, uint32 marker, Span<const uint64> elements,
                                   const VmBuffer* previous = nullptr) noexcept;

    // host의 TagSet 값을 만든다(참조 하나 — host가 Release로 놓거나 창에 둔다, ScriptRuntime 22절
    // a-D2). tags는 명시 태그 번호의 정규형(0이 아니고 오름차순·중복 없음)이다 — VM의 값 같음이
    // slot 비교라 같은 집합이 같은 값이 된다. 빈 집합은 버퍼가 아니라 null 값이다. ledger가 세고
    // 예산은 보지 않는다(host 입력). 실패: tags가 비었거나 정규형이 아니면 InvalidArgument, 단일
    // 버퍼 상한을 넘으면 CapacityExceeded, 할당 실패는 OutOfMemory.
    //   const uint64 tags[] = {first, second}; // first < second
    //   auto made = call.Execution().NewTagSet(tags);
    Result<VmBuffer*> NewTagSet(Span<const uint64> tags) noexcept;

    // Text 버퍼의 host 값 hook(해제·같음)을 둔다(ScriptRuntime 23.2절 b-D5·23.11절). context는
    // hook을 부를 때마다 넘기고, hook과 context는 이 실행 문맥의 Text 버퍼가 모두 풀릴 때까지(실행
    // 문맥·session 소멸 포함) 살아야 한다. 살아 있는 Text 버퍼가 있으면 바꿀 수 없다(false — 이미
    // 만든 값을 다른 hook이 놓지 않게). release가 null이면 hook을 모두 지운다(그 뒤 NewText는
    // WrongContext). same이 null이면 같은 버퍼만 같은 값이다.
    //   execution.SetHostValueHooks(&ReleaseTextValue, &SameTextValue, &runtime);
    bool SetHostValueHooks(VmHostValueRelease release, VmHostValueSame same,
                           void* context) noexcept;

    // 두 Text host 값이 같은 값인지다(같은 값이거나 같음 hook이 참).
    bool HostValuesSame(uint64 left, uint64 right) const noexcept {
        return left == right ||
               (hostValueSame_ != nullptr && hostValueSame_(hostValueContext_, left, right));
    }

    // host의 Text 값을 만든다(참조 하나 — host가 Release로 놓거나 창에 둔다, ScriptRuntime 23.2절
    // b-D5). value는 host가 정한 불투명 값(0이 아님 — 빈 Text는 버퍼가 아니라 null 값)이고,
    // 성공하면 버퍼가 소유한다(0 참조로 풀릴 때 hook이 놓는다). 실패하면 넘겨받지 않는다(호출자가
    // 놓는다). ledger가 세고 예산은 보지 않는다(host 입력). 실패: 해제 hook이 없으면
    // WrongContext(놓을 길 없는 값을 만들지 않는다), value가 0이면 InvalidArgument, 할당 실패는
    // OutOfMemory.
    //   auto made = call.Execution().NewText(reinterpret_cast<uint64>(copy));
    Result<VmBuffer*> NewText(uint64 value) noexcept;

    // 살아 있는 Text 버퍼 수다(hook을 바꿀 수 있는지·host 시험).
    uint64 LiveTexts() const noexcept {
        return liveTexts_;
    }

    // host의 Buf Result 값을 만든다(참조 하나 — host가 Release로 놓거나 창에 둔다, ScriptRuntime
    // 12절). code는 0이면 성공(values가 값 slot — valueBank의 묶음), 아니면 VmErrorResultCode의
    // 실패이고 그때 values는 비어야 한다(VM `OK`·`ERR`와 같은 배치). Buf 값 slot의 버퍼 참조는 늘
    // 넘겨받는다 (실패해도 놓는다 — 호출자는 다시 쥐지 않는다). ledger가 세고 예산은 보지
    // 않는다(host 입력이다). 실패: bank가 범위 밖이거나 값 slot이 31을 넘거나 실패 코드에 값이
    // 있으면 InvalidArgument, 할당 실패는 OutOfMemory.
    Result<VmBuffer*> NewResult(uint64 code, uint8 valueBank, Span<const uint64> values) noexcept;

    // host의 엔진 struct 값을 만든다(참조 하나 — host가 Release로 놓거나 창에 둔다, ScriptRuntime
    // 12절 EI2f5a). 버퍼는 Scalar·Ref·Buf 구역 순(6.5절 — NEWS와 같은 배치)이고 children은 Buf
    // 구역의 자식(null은 null 값)이다. 자식 참조는 늘 넘겨받는다(실패해도 놓는다). ledger가 세고
    // 예산은 보지 않는다(host 입력 — NewString과 같다). 실패: slot 합이 단일 버퍼 상한을 넘으면
    // CapacityExceeded, 할당 실패는 OutOfMemory. 값의 정규형은 Call의 인자와 같은 호출자 책임이다.
    Result<VmBuffer*> NewStruct(Span<const uint64> scalars, Span<const uint64> refs,
                                Span<VmBuffer* const> children) noexcept;

    // struct 버퍼 target의 Buf 구역 index에 child를 둔다(참조 하나를 넘겨받는다 — 이전 자식은
    // 놓는다, InitializeStruct의 Buf 멤버 기본값). target이 struct가 아니거나 index가 구역 밖이면
    // child를 놓고 거짓이다. target을 다른 값이 공유하고 있거나(참조 2 이상) child가 target
    // 자신이어도(순환) 거짓이다(COW 밖 —
    // host가 막 만든 버퍼에만 쓴다).
    bool SetStructChild(VmBuffer* target, uint32 index, VmBuffer* child) noexcept;

    // 참조 하나를 더한다(host가 버퍼를 보관할 때 — 6.2절). null이면 아무것도 하지 않는다.
    void Retain(VmBuffer* buffer) noexcept {
        if (buffer != nullptr) {
            ++buffer->references;
        }
    }

    // 참조 하나를 놓는다(0이면 해제 — 원소의 버퍼도). null이면 아무것도 하지 않는다.
    void Release(VmBuffer* buffer) noexcept;

    // 마지막 Call의 `Log.*` 기록이다(다음 Call 전까지 유효 — 할당 실패한 기록은 빠진다).
    uint32 LogCount() const noexcept {
        return static_cast<uint32>(logs_.Size());
    }

    VmLogLevel LogLevel(uint32 index) const noexcept {
        return logs_[index].level;
    }

    StringView LogMessage(uint32 index) const noexcept {
        return StringView(logText_.Data() + logs_[index].offset, logs_[index].length);
    }

    // 마지막 Call에서 할당 실패로 빠진 `Log.*` 기록 수다(로그는 실행 결과를 바꾸지 않으므로 fault가
    // 아니다 — 기록이 온전해야 하는 host·시험이 본다).
    uint32 DroppedLogs() const noexcept {
        return droppedLogs_;
    }

    // ledger: 살아 있는 버퍼 수와 논리 byte다.
    uint64 LiveBuffers() const noexcept {
        return liveBuffers_;
    }

    uint64 LiveBytes() const noexcept {
        return liveBytes_;
    }

    // 고치려는 컨테이너를 다른 곳도 쥐고 있어 원소까지 모두 복제한 횟수다. 늘어나기만 한다. 필드의
    // 목록을 고치는 코드가 원소 수만큼 느려지는지 볼 때 쓴다(ScriptRuntime 57장).
    uint64 CopiedContainers() const noexcept {
        return copiedContainers_;
    }

private:
    friend class detail::VmLibrary;
    friend class VmDebugger;
    friend class VmSession;
    friend class VmHostCall; // 관찰 문맥(Viewer)

    struct LogEntry {
        VmLogLevel level = VmLogLevel::Info;
        uint32 offset = 0;
        uint32 length = 0;
    };

public:
    // frame 하나다(session의 정지 실행이 보관한다 — SparksRuntime 2.4절).
    struct Frame {
        const VmLinkedModule* link = nullptr; // 이 frame 함수의 모듈(6.5절)
        uint32 function = 0;
        uint32 pc = 0; // 이 frame으로 돌아왔을 때 실행할 명령의 모듈 단어 번호
        uint32 base[BytecodeBankCount] = {};
        bool child = false; // CALLW가 만든 하위 실행 경계(SparksRuntime 2.5절)
    };

private:
    // 중첩 진입 한 깊이의 stack 묶음이다(bank별 레지스터와 frame — CallNested가 바꿔 끼운다).
    struct NestedStacks {
        explicit NestedStacks(Allocator& allocator) noexcept
            : scalars(allocator), refs(allocator), buffers(allocator), frames(allocator) {
        }

        Array<uint64> scalars;
        Array<uint64> refs;
        Array<VmBuffer*> buffers;
        Array<Frame> frames;
    };

private:
    // 새 버퍼 할당의 결과다: 버퍼, 또는 예산·상한 fault(BudgetExceeded), 또는 할당자 실패.
    struct Allocation {
        VmBuffer* buffer = nullptr;
        VmFaultKind fault = VmFaultKind::None;
        ErrorCode error = ErrorCode::None;
    };

    // 지금 frame의 bank별 레지스터 시작이다(컨테이너 명령이 쓴다).
    struct Banks {
        uint64* s = nullptr;
        uint64* r = nullptr;
        VmBuffer** b = nullptr;
    };

    // frame 하나(link의 function, Ref 레지스터 refs부터 available개)의 held 구간을 멈춘다.
    static void ReleaseHeld(const VmLinkedModule& link, uint32 function, uint64* refs,
                            usize available) noexcept;
    // 정지했던 실행(frame·레지스터를 session이 되돌려 놓았다)을 이어 간다(SparksRuntime 2.4절).
    Result<VmCallResult> Continue(const VmLimits& limits) noexcept;
    // host 호출 안의 중첩 진입이다(ScriptRuntime 25장 29.18절 b-D4 — spawn 범위의 `$init`·Awake·
    // Enable). 바깥 실행의 stack 묶음은 그대로 두고(바깥 frame·bank 포인터·VmHostCall 창이
    // 유효하다) 깊이별 예비 묶음 위에서 돈다. 명령 예산은 바깥 조각이 남긴 수이고 쓴 수는 바깥
    // 조각에 더한다. 호출 깊이는 바깥 frame 수를 더해 본다. 정지(AWAIT·CALLW)는 ContractViolation
    // fault다. 인자 규칙은 Call과 같다. 실패: 실행 중이 아니거나(host 호출 밖) 인자가 맞지 않으면
    // InvalidArgument, 할당 실패는 OutOfMemory.
    Result<VmCallResult> CallNested(const VmLinkedModule& linked, uint32 function,
                                    Span<const uint64> scalars, Span<const uint64> refs,
                                    Span<VmBuffer* const> buffers) noexcept;
    // 지금 stack 묶음과 other를 바꾼다(heap 버퍼는 그대로 — 주소가 바뀌지 않는다).
    void SwapStacks(NestedStacks& other) noexcept;
    Result<void> PushFrame(const VmLinkedModule& linked, uint32 function,
                           const uint32 (&base)[BytecodeBankCount]) noexcept;
    Result<VmCallResult> Run(const VmLimits& limits) noexcept;
    // 명령 loop다. Debugged가 참이면 명령마다 VmDebugger::Before를 부른다. 붙지 않은 실행이 그
    // 호출 때문에 느려지지 않게 따로 컴파일한다(SparksDebugger 4.1절).
    template <bool Debugged>
    Result<VmCallResult> RunLoop(const VmLimits& limits) noexcept;
    Result<VmCallResult> MakeFault(VmFaultKind kind, uint32 word, uint64 steps) noexcept;
    // 실행 중 Buf stack을 모두 놓고 frame을 비운다(fault·실행 끝·할당 실패).
    void Unwind() noexcept;
    // Buf stack [begin, end)를 놓고 null로 둔다.
    void ReleaseRange(usize begin, usize end) noexcept;
    // kind 버퍼를 elements개 원소(원소 하나 elementBytes byte)로 만든다. budget이 0이 아니면 예산을
    // 본다.
    Allocation Allocate(VmBufferKind kind, uint64 elements, uint64 elementBytes,
                        uint64 budget) noexcept;
    // 내용 payload byte의 버퍼다(원소 수 상한은 호출자가 본다). count·capacity는 0이다.
    Allocation AllocateBytes(VmBufferKind kind, uint64 payload, uint64 budget) noexcept;
    // 원소를 놓지 않고 버퍼 자체만 해제한다(원소의 참조를 다른 버퍼로 옮긴 뒤).
    void FreeShell(VmBuffer* buffer) noexcept;

    // 컨테이너 명령(NEWA·NEWSET·NEWM·APPEND·PUT·GETE·SETE·LEN·GETKEY·GETVAL — VmContainers.cpp)을
    // 실행한다. 반환: fault 종류(None이면 성공). 할당자 실패는 error.
    VmFaultKind Container(Opcode op, uint32 word, uint32 marker, const Banks& banks, uint64 budget,
                          ErrorCode& error) noexcept;
    // 쓰는 명령 하나의 입력이다. buffers는 넣는 값과 key의 Buf(null이 섞여도 된다), window는 결과를
    // 호출 창에 쓰는 명령(언어 함수)인지다.
    struct WriteInputs {
        Span<VmBuffer* const> buffers;
        bool window = false;
    };

    // 레지스터 slot의 컨테이너를 고쳐도 되고 원소 needed개 자리가 있게 한다(COW 복제·증가). 필드나
    // 바깥 값에 곧 되쓸 버퍼는 함께 쥐었어도 복제하지 않는다(WritesBackInPlace). 빈 컨테이너는
    // marker의 배치를 적는다. 성공하면 부른 쪽은 반드시 값을 바꾼다.
    VmFaultKind Reserve(VmBuffer*& slot, uint64 needed, uint32 marker, uint64 budget,
                        const WriteInputs& inputs, ErrorCode& error) noexcept;
    // 참조가 둘인 레지스터 slot의 버퍼를 그대로 고쳐도 되는지다(VmWriteBack.cpp — ScriptRuntime
    // 57장). 다른 참조 하나가 되쓸 자리이고 뒤의 명령이 반드시 되쓸 때만 참이다. needed는 고친 뒤의
    // 원소 수다.
    bool WritesBackInPlace(VmBuffer* const& slot, uint64 needed,
                           const WriteInputs& inputs) noexcept;
    // 필드 참조 ref의 자리가 stored를 쥐고 있고, 원소가 count개가 된 뒤의 SETF가 fault 없이
    // 끝나는지다.
    bool FieldTakesInPlace(uint32 ref, uint64 object, const VmBuffer* stored,
                           uint64 count) noexcept;
    // StructField 참조 ref의 배치다: TYPE 필드, 또는 엔진 struct 필드의 host 묶음(SparksVm 6.5절).
    bool StructFieldOf(uint32 ref, BytecodeTypeField& out) const noexcept;
    // struct·Buf Result 명령(NEWS·GETSF·SETSF·OK·ERR — VmStructs.cpp)을 실행한다.
    VmFaultKind Structured(Opcode op, uint32 word, uint32 extra, const Banks& banks, uint64 budget,
                           ErrorCode& error) noexcept;
    // 언어 함수 참조 ref를 창 window로 부른다(VmLibrary.cpp — SparksVm 6a절). word는 `CALLL`
    // 명령의 모듈 단어 번호다(`Log.*` 위치).
    VmFaultKind CallLanguage(uint32 ref, const Banks& window, uint64 budget, uint32 word,
                             ErrorCode& error) noexcept;
    // host 명령(GETF·SETF·GETCTX·CALLN·NEWLIT — VmHostCalls.cpp, SparksVm 6.2절)을 실행한다.
    VmFaultKind CallHost(Opcode op, uint32 word, uint32 extra, const Banks& banks,
                         ErrorCode& error) noexcept;
    // 캡처 중 refs[0..count)에 component 초안 handle이 있는지다(EI2f9 f9-D3 — 초안은 버퍼·언어
    // 함수·리터럴 인자로 가지 않는다). 캡처 밖이면 거짓.
    bool DraftAmong(const uint64* refs, uint32 count) const noexcept;
    // NEWC(ScriptRuntime 12절 EI2f9 f9-D3): 초기값 캡처 중에만 host의 초안 handle로 초안을 만든다.
    VmFaultKind NewComponentDraft(uint32 word, const Banks& banks, ErrorCode& error) noexcept;
    // EMIT(SparksRuntime 2.3절)을 session 발행 큐에 넣는다.
    VmFaultKind EmitEvent(uint32 word, const Banks& banks, ErrorCode& error) noexcept;
    // CALLRPC(ScriptRuntime 58장)를 session 발행 큐에 넣는다. at은 그 명령의 모듈 단어 번호다.
    VmFaultKind SendRpc(uint32 word, uint32 at, const Banks& banks, ErrorCode& error) noexcept;
    // handle이 0이 아니고 host가 살아 있다고 답하는지다(SL 4.1절).
    bool Alive(uint64 handle) noexcept;
    // 초기값 캡처 중이라 host 호출·캡처 불가 언어 함수가 막혔는지다(ScriptRuntime 9절).
    bool HostCallsBlocked() const noexcept;
    // 지금 frame이 필드 초기값 함수(`$init`)의 실행인지다. 초기값 캡처와 reload의 새 기본값 만들기
    // 둘 다다. 초기값은 정지하거나 실행·이벤트를 남기지 못한다. reload가 거부되면 아무것도 남지
    // 않아야 한다(SparksReload 6절). 초기값이 부른 host가 다시 들어온 실행은 해당하지 않는다.
    bool FillsInitialValues() const noexcept;
    // CALLV(6.5절)의 대상을 host에 묻는다. native 대상이면 여기서 부르고 target.native가 참이다.
    // Sparks 대상이면 부르는 쪽이 frame을 만든다(target.module·function).
    VmFaultKind ResolveVirtualCall(uint32 ref, const Banks& banks, VmVirtualTarget& target,
                                   ErrorCode& error) noexcept;
    // 오류 코드 code의 Buf Result(값 없음)를 만든다.
    Allocation MakeErrorResult(uint64 code, uint64 budget) noexcept;
    // 방금 끝난 host 호출이 무시한 요청(ignored_)을 지금 frame의 word 자리로 기록하고 마커를
    // 지운다(ScriptRuntime 42장 34.3절 ls3-D1).
    void NoteIgnored(uint32 word) noexcept;
    // 지금 frame의 word 자리(ENDEXEC)에서 `try` 실패가 실행을 끝낸다고 기록한다(ScriptRuntime 48장
    // 35.4절 lg-D7). frame을 자르기 전에 부른다.
    void NoteFailedTry(uint32 word, uint64 errorCode) noexcept;

    Allocator* allocator_;
    const BytecodeModule* module_ = nullptr;
    const VmLinkedModule* link_ = nullptr;
    // 이 실행 문맥을 가진 session(없으면 로컬 필드 명령은 ContractViolation — SparksRuntime 2.2절).
    VmSession* session_ = nullptr;
    // 붙은 디버거다(session에 붙일 때만 — SparksDebugger 4절).
    VmDebugger* debugger_ = nullptr;
    // 방금 끝난 host 호출의 VmHostCall::Ignore 값이다(0이면 없음). 실행 루프가 host 호출 앞에서
    // 비우고, 호출이 성공으로 돌아오면 NoteIgnored로 기록한다. 실패·fault로 끝난 호출의 값은
    // 기록하지 않는다(fault 진단이 위치를 준다 — 42장 34.3절 ls3-D1).
    uint32 ignored_ = 0;
    // 방금 원소 수 상한을 넘긴 SETF의 필드 참조다. 그 fault를 만드는 MakeFault가 싣고 비운다.
    uint32 limitedField_ = NoBytecodeIndex;
    // 지금 명령의 다음 명령이다(모듈 단어 번호). 버퍼를 고치는 명령 앞에서만 적는다.
    uint32 nextWord_ = 0;
    // 복제하지 않고 고친 필드의 버퍼와, 값이 정말 바뀌었는지다(57장 ip-D5). 필드와 레지스터가 같은
    // 버퍼라 SETF가 견줄 수 없다. 다음 SETF가 읽고 비운다. 비교에만 쓰고 가리키는 곳을 읽지 않는다.
    const VmBuffer* writtenInPlace_ = nullptr;
    bool inPlaceChanged_ = false;
    uint64 copiedContainers_ = 0;
    // 참이면 Call이 로그 기록을 지우지 않는다(session의 hook 사슬이 여러 호출의 기록을 모은다).
    bool keepLogs_ = false;
    // Call이 실행 중이다(host 콜백 안에서 같은 실행 문맥을 다시 부르면 바깥 frame·레지스터가 무효가
    // 된다 — 그런 Call은 InvalidArgument, LC6a 리뷰 S2).
    bool running_ = false;
    // bank별 레지스터 stack이다. Buf slot은 null이 아니면 참조 하나를 가진다.
    Array<uint64> scalars_;
    Array<uint64> refs_;
    Array<VmBuffer*> buffers_;
    Array<Frame> frames_;
    Array<uint64> returned_;
    Array<VmBuffer*> returnedBuffers_;
    uint64 liveBuffers_ = 0;
    uint64 liveBytes_ = 0;
    // Text 버퍼의 host 값 해제 hook과 그 문맥, 살아 있는 Text 버퍼 수다(b-D5).
    VmHostValueRelease hostValueRelease_ = nullptr;
    VmHostValueSame hostValueSame_ = nullptr;
    void* hostValueContext_ = nullptr;
    uint64 liveTexts_ = 0;
    // 언어 함수 묶음(참조 번호별 — VmLibrary가 배치를 정한다)과 그 모듈, Random·로그 상태.
    RandomStream random_{0}; // session 밖 실행만 쓴다(VmSession::CurrentRandom)
    // 재개한 하위 실행의 바깥 frame 수(누적 호출 깊이 — SparksRuntime 2.5절, LC6c2 리뷰 B1).
    uint32 depthBase_ = 0;
    // 중첩 진입(CallNested)의 깊이별 예비 stack 묶음과 지금 깊이다. 지금 돌고 있는 Run의 명령
    // 예산(hostLimits_)과 쓴 수(runSteps_ — Run의 지역), 그 Run의 host 호출 안 중첩 진입이 쓴
    // 수(nestedSteps_ — Run이 host 호출에서 돌아와 더한다)다. Run 밖에서는 null이다.
    Array<NestedStacks> nestedStacks_;
    uint32 nestedDepth_ = 0;
    const VmLimits* hostLimits_ = nullptr;
    const uint64* runSteps_ = nullptr;
    uint64 nestedSteps_ = 0;
    Array<LogEntry> logs_;
    uint32 droppedLogs_ = 0;
    Array<char> logText_;
};

} // namespace rocks::sparks
