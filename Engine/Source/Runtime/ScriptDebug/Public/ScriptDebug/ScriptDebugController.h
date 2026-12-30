#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Json.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Platform/Atomics.h>
#include <Platform/Sync.h>
#include <ScriptDebug/ScriptDebugBreakpoints.h>
#include <ScriptDebug/ScriptDebugProbe.h>
#include <ScriptDebug/ScriptDebugPump.h>
#include <SparksDebugLink/DebugLinkServer.h>
#include <SparksVm/VmDebugger.h>
#include <SparksVm/VmSession.h>
#include <SparksVm/VmValueView.h>

// adapter의 요청을 VM 디버거에 잇는 쪽이다(Docs/Design/SparksDebugger.ko.md 5.2·5.3절, DB4). 채널은
// 프로그램이 사는 동안 열려 있고, VM session은 게임을 시작하고 끝낼 때 묶고 푼다. 그래서 편집기에
// 한 번 붙은 디버거는 게임을 다시 시작해도 그대로다.
//
// 사용 예(ScriptDebugSubsystem이 하는 일):
//   controller.Open("Castle", "Strata");               // 프로그램 시작
//   controller.Bind(runtime.Session(), host);          // 게임 시작
//   controller.Poll();                                 // 프레임마다, 실행 밖에서
//   controller.Unbind();                               // 게임 끝
//   controller.Close();                                // 프로그램 끝
//
// 스레드: 모두 게임 스레드에서 부른다(WriteLog만 아무 스레드).

namespace rocks {

// 엔진이 가진 값(객체·엔진 struct)의 자식 하나다. 글자를 모두 소유한다.
struct ScriptDebugField {
    explicit ScriptDebugField(Allocator& allocator) noexcept
        : name(allocator), type(allocator), value(allocator) {
    }

    String name;             // `Health`, `[3]`, `["key"]`
    String type;             // Sparks 표기(`int32`, `Array<Door>`)
    String value;            // 한 줄 표기
    uint64 object = 0;       // 살아 있는 객체 참조면 그 VM 값이다(펼치면 그 객체의 필드가 보인다)
    bool expandable = false; // 이 값 안에 자식이 있다
};

// 게임의 이름과 객체를 아는 쪽이다. VM이 모르는 값의 표기는 VmValueHost가 정한다.
class ScriptDebugHost : public sparks::VmValueHost {
public:
    // 엔진 값 owner(sparks::VmIsEngineValue)에서 within 경로가 가리키는 값의 자식 가운데
    // first번부터 count개를 out에 둔다(이전 내용은 지운다). within은 ScriptDebugField::name을 이은
    // 글자
    // (`Hinge.Limits[2]`)이고 비면 owner 자신이다. 객체의 Sparks 클래스 필드는 VM이 보이므로 뺀다.
    // 실패: 할당 실패는 OutOfMemory. 읽을 수 없는 자리는 까닭을 값으로 적은 자식 하나로 남긴다.
    virtual Result<void> Fields(const sparks::VmValueView& owner, StringView within, uint32 first,
                                uint32 count, Array<ScriptDebugField>& out) noexcept {
        static_cast<void>(owner);
        static_cast<void>(within);
        static_cast<void>(first);
        static_cast<void>(count);
        out.Clear();
        return Result<void>::Success();
    }

    // 멈췄던 실행이 이어진다. stoppedNanoseconds는 멈춰 있던 시간이다.
    virtual void OnResumed(uint64 stoppedNanoseconds) noexcept {
        static_cast<void>(stoppedNanoseconds);
    }

    // 변수 창의 World 구역을 채운다: writer의 열린 객체에 이름과 글자 값을 쓴다.
    virtual void DescribeWorld(JsonWriter& writer) noexcept {
        static_cast<void>(writer);
    }

    // 객체 object(VM Ref 값)의 path 자리를 사람이 적은 text로 바꾼다. 엔진의 텍스트 대입과 같은
    // 길을 지난다: setter, 값 검증, Changed가 그대로다. 실패하면 까닭을 reason에 붙인다.
    virtual bool SetField(uint64 object, StringView path, StringView text,
                          StringBuilderBase& reason) noexcept {
        static_cast<void>(object);
        static_cast<void>(path);
        static_cast<void>(text);
        reason.Append("The fields of this value cannot be changed");
        return false;
    }
};

class ROCKS_SCRIPTDEBUG_API ScriptDebugController final : private sparks::VmDebugClient,
                                                          private sparks::DebugLinkReceiver {
public:
    // pump는 이 객체보다 오래 산다.
    ScriptDebugController(Allocator& allocator, ScriptDebugPump& pump) noexcept;
    // 묶인 session이 없어야 한다(Unbind 먼저).
    ~ScriptDebugController() noexcept override;
    ScriptDebugController(const ScriptDebugController&) = delete;
    ScriptDebugController& operator=(const ScriptDebugController&) = delete;

    // 디버거를 받기 시작한다. project와 kind는 고를 때 보이는 이름이다. 실패는
    // sparks::DebugLinkServer::Open과 같다.
    Result<void> Open(StringView project, StringView kind) noexcept;
    void Close() noexcept;

    bool IsOpen() const noexcept {
        return server_.IsOpen();
    }

    // 게임이 시작됐다. session과 host는 Unbind까지 살아 있어야 한다. 이미 묶였으면 WrongContext다.
    Result<void> Bind(sparks::VmSession& session, ScriptDebugHost& host) noexcept;

    // 게임이 끝났다. 실행 중이 아니어야 한다.
    void Unbind() noexcept;

    // 디버거가 붙어 있는지다.
    bool IsAttached() const noexcept {
        return connection_ != 0;
    }

    bool IsBound() const noexcept {
        return session_ != nullptr;
    }

    // 쌓인 요청을 처리한다. 실행 중이 아닐 때 프레임마다 한 번 부른다.
    void Poll() noexcept;

    // 붙은 디버거가 breakpoint를 다 정할 때까지(`start` 요청) 기다린다. 첫 수명 hook을 부르기 전에
    // 부른다. 붙은 디버거가 없으면 untilAttached일 때만 붙기를 기다리고, `start`를 보내지 않고
    // 떠난 디버거는 붙지 않은 것과 같다. 열려 있지 않거나 묶이지 않았으면 바로 돌아온다.
    void WaitForStart(bool untilAttached = true) noexcept;

    // 멈춰 있으면 breakpoint를 지우고 이어 가게 한다. 다음 Bind까지 다시 멈추지 않는다. 멈춰 있는
    // 동안 게임을 끝내라는 요청을 받은 프로그램이 부른다. ScriptDebugPump::Wait가 false를 돌려주면
    // 제어기가 부른다.
    void Abandon() noexcept;

    // 멈춰 있으면 디버거의 요청 없이 이어 간다. breakpoint는 그대로다. 디버거가 시작하라고 하기를
    // 기다리는 중이면(WaitForStart) 그만 기다린다. 프로그램의 Resume 단추가 부른다.
    void Continue() noexcept;

    bool IsStopped() const noexcept {
        return stopped_;
    }

    // 붙은 디버거의 출력 창에 한 줄을 보낸다(아무 스레드). 붙은 디버거가 없으면 버린다.
    void WriteLog(StringView level, StringView category, StringView text) noexcept;

private:
    using Request = Result<void> (ScriptDebugController::*)(const JsonValue& request,
                                                            JsonWriter& answer) noexcept;

    // 처리할 수 있는 때다.
    enum class When : uint8 {
        Always,
        Bound,
        Stopped
    };

    struct Command {
        StringView name;
        Request handler;
        When when;
    };

    // 멈춰 있는 동안 펼칠 수 있는 값이다. 버퍼에 참조 하나를 쥔다(DB-D9).
    struct Expandable {
        explicit Expandable(Allocator& allocator) noexcept : within(allocator), path(allocator) {
        }

        sparks::VmValueView value;
        String within;     // 엔진 값이면 value 안의 자리(비면 value 자신)
        uint64 object = 0; // 이 값을 필드로 가진 객체(없으면 0 — 바꿀 수 없다)
        String path;       // object에서 이 값까지의 경로
    };

    // ---- VmDebugClient ----
    sparks::VmStopAction OnStopped(sparks::VmDebugger& debugger,
                                   const sparks::VmStop& stop) noexcept override;
    void OnModuleUnavailable(const sparks::VmLinkedModule& module,
                             ErrorCode error) noexcept override;
    // ---- DebugLinkReceiver ----
    bool OnReceived(StringView message) noexcept override;
    void OnQueued() noexcept override;

    // 붙은 연결과 묶인 session이 모두 있으면 디버거를 붙이고 알린다.
    void Start() noexcept;
    // breakpoint를 지우고 fault에도 멈추지 않게 한다.
    void Disarm() noexcept;
    // 멈춘 실행을 이어 가고 디버거에 알린다(`continued`).
    void ResumeUnasked() noexcept;
    // 받는 스레드가 pause 요청을 실행에 바로 넘겨도 되는지 정한다.
    void AllowPause(bool allowed) noexcept;
    void Take(sparks::DebugLinkEvent& event) noexcept;
    void Handle(StringView message) noexcept;
    // Breakpoint 정지에서 멈출지 정하고 로그 breakpoint의 글자를 보낸다.
    bool Accepts(const sparks::VmStop& stop) noexcept;
    // 로그 한 줄을 보낸다. stop이 있으면 그 자리도 적는다(아무 스레드).
    void WriteOutput(StringView level, StringView category, StringView text,
                     const sparks::VmStop* stop) noexcept;
    // 답이나 이벤트를 보낸다. 만들다 실패했으면 까닭을 로그에 남긴다.
    void Send(const StringBuilderBase& text, const Result<void>& finished) noexcept;
    // 마지막으로 알린 뒤 모듈 구성이 바뀌었는지다(reload, 추가).
    bool ModulesChanged() noexcept;
    // 경로가 path인 실행 중인 모듈이다. 없으면 nullptr.
    const sparks::BytecodeModule* FindModule(StringView path) const noexcept;
    void ReleaseExpandables() noexcept;

    // ---- 요청 ----
    Result<void> Modules(const JsonValue& request, JsonWriter& answer) noexcept;
    Result<void> MatchLines(const JsonValue& request, JsonWriter& answer) noexcept;
    Result<void> SetBreakpoints(const JsonValue& request, JsonWriter& answer) noexcept;
    Result<void> SetStopOnFault(const JsonValue& request, JsonWriter& answer) noexcept;
    Result<void> StartRunning(const JsonValue& request, JsonWriter& answer) noexcept;
    Result<void> Pause(const JsonValue& request, JsonWriter& answer) noexcept;
    Result<void> Resume(const JsonValue& request, JsonWriter& answer) noexcept;
    Result<void> Executions(const JsonValue& request, JsonWriter& answer) noexcept;
    Result<void> Frames(const JsonValue& request, JsonWriter& answer) noexcept;
    Result<void> Locals(const JsonValue& request, JsonWriter& answer) noexcept;
    Result<void> Children(const JsonValue& request, JsonWriter& answer) noexcept;
    Result<void> Evaluate(const JsonValue& request, JsonWriter& answer) noexcept;
    Result<void> SetLocal(const JsonValue& request, JsonWriter& answer) noexcept;
    Result<void> SetField(const JsonValue& request, JsonWriter& answer) noexcept;
    Result<void> World(const JsonValue& request, JsonWriter& answer) noexcept;

    static const Command* FindCommand(StringView name) noexcept;
    // 요청의 정수 칸이다. 없거나 범위를 벗어나면 refusal_에 까닭을 남기고 InvalidArgument다.
    Result<uint32> Number(const JsonValue& request, StringView name) noexcept;
    Result<StringView> Text(const JsonValue& request, StringView name) noexcept;
    Result<void> Refuse(StringView reason) noexcept;
    // 변수 하나를 쓴다. 펼칠 수 있으면 번호를 붙인다.
    void WriteVariable(JsonWriter& answer, StringView name, const sparks::VmValueView& value,
                       const Expandable* parent = nullptr) noexcept;
    void WriteField(JsonWriter& answer, const ScriptDebugField& field, usize parent) noexcept;
    // 펼칠 수 있는 값을 적어 두고 그 번호를 `ref`로 쓴다. children이 0이면 수를 모르는 값이다.
    void WriteReference(JsonWriter& answer, Expandable&& item, uint32 children) noexcept;
    // 요청의 `ref`가 가리키는 expandables_ 번호다.
    Result<usize> FindExpandable(const JsonValue& request) noexcept;

    Allocator& allocator_;
    ScriptDebugPump& pump_;
    sparks::DebugLinkServer server_;
    sparks::VmDebugger debugger_;
    ScriptDebugBreakpoints breakpoints_;
    sparks::VmSession* session_ = nullptr;
    ScriptDebugHost* host_ = nullptr;
    uint64 connection_ = 0; // 붙은 디버거(없으면 0)
    bool started_ = false;  // `start`를 받았다
    bool abandoned_ = false;
    bool detaching_ = false; // 실행이 끝나면 뗀다
    bool stopped_ = false;
    bool resuming_ = false;
    bool waiting_ = false; // WaitForStart가 기다리는 중이다
    sparks::VmStopAction action_ = sparks::VmStopAction::Continue;
    uint64 modulesSeen_ = 0; // 알린 모듈 구성(VmDebugger::Revision)
    Array<Expandable> expandables_;
    // expandables_의 값이 타입 표를 쓰는 식들이다.
    Array<UniquePtr<ScriptDebugProbe>> probes_;
    StringBuilder<256> refusal_; // 요청 하나의 거절 사유
    // 받는 스레드가 pause를 바로 넘기는 자리다. 묶고 푸는 동안의 경쟁은 mutex가 막는다.
    platform::Mutex pauseMutex_;
    bool canPause_ = false;
    // 받은 pause의 수와, 그중 읽는 스레드가 바로 실행에 알린 마지막 것의 순번이다. 알리지 못한 것은
    // 게임 스레드가 차례가 됐을 때 알린다.
    uint64 receivedPauses_ = 0;
    uint64 appliedPause_ = 0;
    uint64 handledPauses_ = 0;
    platform::Atomic<uint64> logConnection_{0};
};

} // namespace rocks
