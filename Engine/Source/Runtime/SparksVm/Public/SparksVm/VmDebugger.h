#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Platform/Atomics.h>
#include <SparksVm/Vm.h>

// 실행 중인 Sparks 코드를 문장 앞에서 멈추고 한 문장씩 진행하고 레지스터를 읽는다
// (Docs/Design/SparksDebugger.ko.md 4절, DB2). session 하나에 하나를 붙인다. 통신·창·이름 표시는
// 모른다 — 멈추면 client를 부르고, client가 돌아올 때까지 실행은 그 자리에 있다.
//
// 사용 예:
//   class Client final : public VmDebugClient {
//       VmStopAction OnStopped(VmDebugger& debugger, const VmStop& stop) noexcept override {
//           Array<VmDebugLocal> locals(allocator);
//           debugger.Locals(0, 0, locals);      // 맨 위 frame의 지역 변수
//           return VmStopAction::StepOver;      // 다음 문장까지
//       }
//   };
//   VmDebugger debugger(allocator, client);
//   debugger.Attach(session);
//   const uint32 lines[] = {12};
//   uint32 matched[1] = {};
//   debugger.SetBreakpoints("Doors.Gate", lines, matched); // matched[0] = 맞춘 줄(없으면 0)
//
// 스레드: RequestPause 말고는 모두 session의 스레드에서 부른다. 수명: client와 session은 붙어 있는
// 동안 살아 있어야 한다(session이 먼저 사라지면 스스로 뗀다).
//
// Release 빌드의 VM에는 정지 지점이 없다: Attach가 Unsupported다.

namespace rocks::sparks {

// 컴파일한 식이나 문장의 결과를 담는 지역 변수의 이름이다. 그 타입 표기가 결과의 타입이다.
inline constexpr StringView VmResultLocal = "$result";

class VmDebugger;
class VmSession;
struct VmBuffer;

enum class VmStopReason : uint8 {
    Breakpoint, // breakpoint가 있는 문장 앞
    Step,       // step이 끝난 문장 앞
    Pause,      // RequestPause 뒤 처음 만난 문장 앞
    Fault       // fault가 난 명령(stack을 풀기 전 — 돌아오면 fault를 원래대로 처리한다)
};

// 멈춘 뒤 이어 가는 방법이다. Fault에서는 그 실행이 끝나므로 step은 남은 바깥 실행에 적용된다.
enum class VmStopAction : uint8 {
    Ignore,   // 멈추지 않은 것으로 한다: 진행하던 step이 그대로 남는다(거짓 조건·횟수·로그
              // breakpoint)
    Continue, // 다음 breakpoint까지
    StepOver, // 같은 깊이나 바깥의 다음 문장까지
    StepInto, // 다음 문장까지(부른 함수 안으로)
    StepOut   // 지금 함수를 부른 쪽의 다음 문장까지
};

// 정지 한 번이다. module은 빌린 포인터다(OnStopped 안에서만 쓴다).
struct VmStop {
    VmStopReason reason = VmStopReason::Step;
    VmFaultKind fault = VmFaultKind::None; // reason이 Fault일 때
    const VmLinkedModule* module = nullptr;
    uint32 function = NoBytecodeIndex;
    uint32 address = 0;        // 함수 안 명령 주소
    BytecodeLocation location; // 문장의 첫 글자(Fault는 명령의 원문 위치)
};

// 멈춘 stack 하나의 frame이다(0번이 맨 위). module은 멈춰 있는 동안 유효하다.
struct VmDebugFrame {
    const VmLinkedModule* module = nullptr;
    uint32 function = NoBytecodeIndex;
    uint32 address = 0;        // 지금 명령, 부르는 쪽 frame이면 그 호출 명령의 함수 안 주소
    BytecodeLocation location; // 그 명령의 원문 위치(문장의 첫 명령이면 문장의 첫 글자)
    bool nativeCaller = false; // 이 frame을 native 함수가 불렀다(다음 frame과의 사이가 native 경계)
};

// 지역 변수 하나의 지금 자리다. 값이 레지스터에 남아 있지 않은 변수는 available이 거짓이고 slot이
// 비어 있다(다른 변수의 값을 대신 보이지 않는다 — SparksDebugger 3절 DB-D6).
struct VmDebugLocal { // 식의 결과는 이름이 VmResultLocal인 지역이다
    StringView name;  // 모듈 문자열(멈춰 있는 동안 유효)
    StringView type;  // 타입 표기
    BytecodeBank bank = BytecodeBank::Scalar;
    bool parameter = false;
    bool available = false;
    Span<const uint64> values;     // Scalar·Ref bank의 slot
    Span<VmBuffer* const> buffers; // Buf bank의 slot(빌린 참조 — 오래 쥐려면 Retain)
};

// 식 하나를 계산한 값이다(VmDebugger::Evaluate). 다음 Evaluate나 이어 갈 때까지 유효하다.
struct VmDebugResult {
    StringView type; // 타입 표기(식 모듈의 것 — 다른 모듈의 선언은 `<import 경로>:` 접두가 있다)
    BytecodeBank bank = BytecodeBank::Scalar;
    Span<const uint64> values;     // Scalar·Ref bank의 slot
    Span<VmBuffer* const> buffers; // Buf bank의 slot(빌린 참조 — 오래 쥐려면 Retain)
};

// `await`로 정지해 있는 실행 하나다.
struct VmDebugExecution {
    uint32 stack = 0;    // Frames·Locals에 줄 stack 번호(0은 지금 실행)
    uint64 instance = 0; // 그 실행의 instance handle(없으면 0)
};

// 정지를 받는 쪽이다.
class VmDebugClient {
public:
    virtual ~VmDebugClient() noexcept = default;

    // 실행이 멈췄다. 돌아오면 돌려준 방법으로 이어 간다. 이 안에서 debugger의 읽기·쓰기와
    // SetBreakpoints를 부를 수 있다. session의 실행 진입(hook·이벤트·Advance)은 실행 중이라
    // 거부된다.
    virtual VmStopAction OnStopped(VmDebugger& debugger, const VmStop& stop) noexcept = 0;

    // module의 정지 자리 표를 만들지 못했다(할당 실패). 그 모듈에서는 다음에 표를 다시 만들 때까지
    // 멈추지 않는다.
    virtual void OnModuleUnavailable(const VmLinkedModule& module, ErrorCode error) noexcept = 0;
};

// line을 덮는 함수에서 그 줄이나 그 뒤 첫 문장의 줄이다(없으면 0). 여러 함수가 덮으면 가장 좁은
// 함수를 쓴다.
//
//   VmBreakpointLine(module, 4); // 4번 줄이 비었고 6번 줄에 다음 문장이 있으면 6
ROCKS_SPARKSVM_API uint32 VmBreakpointLine(const BytecodeModule& module, uint32 line) noexcept;

// line의 breakpoint가 멈추는 문장들의 자리를 out에 둔다(이전 내용은 지운다). 보통 하나이고, 한 줄에
// 함수가 여럿이면 함수마다 하나다. 멈출 문장이 없으면 비어 있다. 실패: 할당 실패는 OutOfMemory.
ROCKS_SPARKSVM_API Result<void> VmBreakpointPlaces(const BytecodeModule& module, uint32 line,
                                                   Array<BytecodeLocation>& out) noexcept;

class ROCKS_SPARKSVM_API VmDebugger final {
public:
    VmDebugger(Allocator& allocator, VmDebugClient& client) noexcept;
    // 붙어 있으면 뗀다.
    ~VmDebugger() noexcept;
    VmDebugger(const VmDebugger&) = delete;
    VmDebugger& operator=(const VmDebugger&) = delete;

    // session에 붙인다. 실패: 이미 붙었거나 session에 다른 디버거가 있거나 실행 중이면
    // WrongContext, Release 빌드면 Unsupported.
    Result<void> Attach(VmSession& session) noexcept;

    // 뗀다. breakpoint 요청은 남는다(다른 session에 붙이면 다시 쓴다). 진행하던 step은 버린다.
    // 실행 중(OnStopped 안 포함)이면 떼지 않고 false다 — 그때는 breakpoint를 지우고 Continue로
    // 돌아간 뒤 실행이 끝나고 뗀다.
    bool Detach() noexcept;

    bool Attached() const noexcept {
        return session_ != nullptr;
    }

    // 모듈의 import 경로 path의 breakpoint를 lines로 바꾼다(빈 목록이면 모두 지운다). 줄은 1부터
    // 센다. matched[i]에는 lines[i]를 맞춘 줄을 둔다(session에 그 경로의 모듈이 없거나 맞출 문장이
    // 없으면 0). 줄은 요청한 대로 기억하므로 나중에 더하거나 reload한 모듈에도 다시 맞춘다. 실패:
    // matched가 lines보다 짧으면 InvalidArgument, 할당 실패는 OutOfMemory(이전 요청이 남는다).
    Result<void> SetBreakpoints(StringView path, Span<const uint32> lines,
                                Span<uint32> matched) noexcept;

    // 모든 경로의 breakpoint를 지운다.
    void ClearBreakpoints() noexcept;

    // session의 모듈 구성이 바뀔 때마다(추가·reload) 커지는 수다. LinkProbe로 이은 식은 이 수와
    // frame의 모듈(VmStop::module)이 같은 동안만 쓴다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    // fault에서 멈출지다(기본 켬).
    void SetStopOnFault(bool enabled) noexcept {
        stopOnFault_ = enabled;
    }

    // 다음에 만나는 문장 앞에서 멈추게 한다. 아무 스레드에서나 부른다. 멈춰 있는 동안(OnStopped 안)
    // 부르면 이어 간 뒤 첫 문장에서 다시 멈춘다.
    void RequestPause() noexcept {
        pause_.Store<platform::MemoryOrder::Release>(true);
    }

    // 아직 멈추지 않은 pause 요청을 버린다. 아무 스레드에서나 부른다.
    void CancelPause() noexcept {
        pause_.Store<platform::MemoryOrder::Release>(false);
    }

    // ---- 멈춰 있는 동안 ----

    // 정지 실행들이다. 실행 중이 아닐 때도 부를 수 있다. 실패: 할당 실패는 OutOfMemory.
    Result<void> Suspended(Array<VmDebugExecution>& out) const noexcept;

    // stack의 frame들을 맨 위부터 out에 둔다(이전 내용은 지운다). stack 0은 지금 실행이고 중첩
    // 진입의 바깥 frame까지 포함한다. 실패: 없는 stack은 NotFound, 할당 실패는 OutOfMemory.
    Result<void> Frames(uint32 stack, Array<VmDebugFrame>& out) const noexcept;

    // stack의 frame번 frame에서 보이는 지역 변수다(값을 얻은 순). 아직 값이 없는 변수는 없다.
    // 실패: 없는 자리는 NotFound, 할당 실패는 OutOfMemory.
    Result<void> Locals(uint32 stack, uint32 frame, Array<VmDebugLocal>& out) const noexcept;

    // 이름이 name인 Scalar·Ref 지역의 slot을 values로 바꾼다. 값의 정규형은 호출자 책임이다
    // (VmExecution::Call의 인자와 같다). 실패: 없거나 값이 남아 있지 않으면 NotFound, slot 수가
    // 다르거나 Buf 지역이면 InvalidArgument, 유지 자원(LoopHandle 등 — 함수가 블록 끝에서 해제한다)
    // 지역이면 Unsupported.
    Result<void> SetLocal(uint32 stack, uint32 frame, StringView name,
                          Span<const uint64> values) noexcept;

    // 이름이 name인 Buf 지역(slot 하나)을 value로 바꾼다. value의 참조는 실패해도 넘겨받는다.
    Result<void> SetLocalBuffer(uint32 stack, uint32 frame, StringView name,
                                VmBuffer* value) noexcept;

    // 그 frame이 실행 중인 모듈이다. 없는 자리면 nullptr이다.
    const VmLinkedModule* FrameModule(uint32 stack, uint32 frame) const noexcept;

    // 컴파일러가 낸 식 모듈 code(Compilation::ProbeBytecode)를 그 frame이 실행 중인 모듈과
    // session의 다른 모듈에 잇는다. code와 out은 쓰는 동안 살아 있어야 하고, 식의 결과를 보는
    // 동안에도 그렇다. 실패: 없는 자리는 NotFound, 식 모듈이 아니거나 이을 수 없으면
    // InvalidArgument이고 까닭을 reason에 붙인다. 할당 실패는 OutOfMemory.
    Result<void> LinkProbe(uint32 stack, uint32 frame, const BytecodeModule& code,
                           VmLinkedModule& out, StringBuilderBase& reason) const noexcept;

    // 이은 식을 그 frame의 지역 변수로 계산한다. OnStopped 안에서만 부른다. 식 안에서는 멈추지
    // 않고, 명령은 100만까지 쓰며 게임 실행의 예산과 fault 횟수에 들지 않는다. 게임의 Random은
    // 진행하지 않고(사본에서 뽑는다) 로그는 부르기 전으로 되돌린다. 실패: 멈춰 있지 않으면
    // WrongContext, 없는 자리는 NotFound, 식이 읽는 지역의 값이 남아 있지 않거나 식이 fault면
    // InvalidArgument이고 까닭을 reason에 붙인다. 할당 실패는 OutOfMemory.
    Result<void> Evaluate(uint32 stack, uint32 frame, const VmLinkedModule& probe,
                          VmDebugResult& out, StringBuilderBase& reason) noexcept;

private:
    friend class VmExecution;
    friend class VmSession;

    // 모듈 하나의 정지 자리다(단어마다 bit 하나).
    struct ModuleStops {
        explicit ModuleStops(Allocator& allocator) noexcept
            : statements(allocator), breakpoints(allocator) {
        }

        const VmLinkedModule* link = nullptr; // 견주기만 한다
        uint64 generation = 0;
        Array<uint64> statements;
        Array<uint64> breakpoints;
    };

    struct Request {
        explicit Request(Allocator& allocator) noexcept : path(allocator), lines(allocator) {
        }

        String path;
        Array<uint32> lines;
    };

    // stack 하나를 읽는 창이다(지금 실행·중첩 진입의 바깥·정지 실행이 같은 모양).
    struct StackView {
        Span<const VmExecution::Frame> frames;
        Span<uint64> scalars;
        Span<uint64> refs;
        Span<VmBuffer*> buffers;
        bool running = false; // 지금 도는 stack(맨 위 pc가 지금 명령이다)
    };

    static bool Bit(const Array<uint64>& bits, uint32 word) noexcept {
        return ((bits[word >> 6] >> (word & 63)) & 1) != 0;
    }

    // ---- 실행이 부르는 자리 ----

    // 명령 at 앞이다(실행 loop의 맨 앞). 대부분의 명령은 bit 하나를 보고 끝난다.
    void Before(VmExecution& execution, uint32 at) noexcept {
        if (inside_) {
            return; // 멈춰 있는 동안 도는 실행은 디버거의 식뿐이다
        }

        // 링크 번호는 process에서 겹치지 않는다: 놓은 모듈의 자리에 다른 모듈이 와도 옛 표를 쓰지
        // 않는다.
        if (execution.link_ != link_ || execution.link_->generation_ != generation_) {
            Select(*execution.link_);
        }

        if (step_ == VmStopAction::StepOver && current_ == stepExecution_) {
            // 멈춘 함수에서 나왔으면 그 깊이의 step이다(`F(G())`의 G에서 나온 뒤 F는 건넌다).
            const uint32 depth =
                execution.depthBase_ + static_cast<uint32>(execution.frames_.Size());
            stepDepth_ = depth < stepDepth_ ? depth : stepDepth_;
        }

        if (stops_ == NoBytecodeIndex) {
            return;
        }

        const ModuleStops& stops = modules_[stops_];
        const bool armed =
            step_ != VmStopAction::Continue || pause_.Load<platform::MemoryOrder::Relaxed>();
        if (Bit(armed ? stops.statements : stops.breakpoints, at)) {
            Reached(execution, at);
        }
    }

    void Reached(VmExecution& execution, uint32 at) noexcept;
    // 지금 실행에서 멈출 수 있는지다(식 평가·임시 실행이 아니다).
    bool Stoppable(const VmExecution& execution) const noexcept;
    void Fault(VmExecution& execution, VmFaultKind kind, uint32 at) noexcept;
    VmStopAction Stop(VmExecution& execution, VmStopReason reason, VmFaultKind fault,
                      uint32 at) noexcept;
    // link의 정지 자리 표를 고른다(없으면 만든다).
    void Select(const VmLinkedModule& link) noexcept;
    Result<uint32> Build(const VmLinkedModule& link) noexcept;
    // 요청한 breakpoint를 module의 표에 표시한다.
    void Mark(const BytecodeModule& module, ModuleStops& stops) const noexcept;
    // 모듈이나 요청이 바뀌었다: 표를 모두 버린다(다음에 실행하는 명령이 다시 만든다).
    void ForgetModules() noexcept;
    // link의 표만 버린다(VmSession::ForgetCode).
    void ForgetModule(const VmLinkedModule& link) noexcept;
    // session의 모듈이 바뀌었다.
    void ModulesChanged() noexcept {
        ++revision_;
        ForgetModules();
    }

    void ReleaseEvaluated() noexcept;

    // 실행 조각을 시작한다. execution은 정지 실행이 보관한 번호이고 0이면 새 실행이다. 그 번호를
    // 돌려준다.
    uint64 Begin(uint64 execution) noexcept;
    // 지금 실행에서 깊이 depth보다 깊은 부분이 하위 정지 실행으로 갈라졌다. 새 번호를 돌려준다.
    uint64 Split(uint32 depth) noexcept;
    // execution이 끝났다. 그 step은 기다리던 실행 next로 옮기거나(0이면) 버린다.
    void Finish(uint64 execution, uint64 next) noexcept;

    // stack의 part번 창이다(0은 맨 위, 다음은 중첩 진입의 바깥 — 정지 실행은 0뿐). 없으면 false.
    bool ViewStack(uint32 stack, uint32 part, StackView& out) const noexcept;
    // stack의 frame번 frame이 속한 창과 그 안의 자리다(창 안 번호 — 0이 맨 아래).
    bool FindFrame(uint32 stack, uint32 frame, StackView& out, usize& index) const noexcept;
    static uint32 WordOf(const StackView& view, usize index) noexcept;
    static usize SlotOf(const VmExecution::Frame& frame, const BytecodeLocal& local) noexcept;
    // local이 그 frame의 지금 주소에서 보이는지, 값이 레지스터에 남아 있는지다.
    static bool Covers(const StackView& view, usize index, const BytecodeLocal& local) noexcept;
    // Ref 자리 slot(view 안)이 어느 frame의 유지 자원 자리인지다.
    static bool Held(const StackView& view, usize slot) noexcept;
    static bool Available(const StackView& view, usize index, const BytecodeLocal& local) noexcept;
    // 이름이 name이고 Buf(buffer)인지와 slot 수가 맞는 지역의 첫 slot 자리(view 안)와 bank다.
    Result<usize> FindLocal(uint32 stack, uint32 frame, StringView name, bool buffer, usize slots,
                            StackView& view, BytecodeBank& bank) const noexcept;

    Allocator* allocator_;
    VmDebugClient* client_;
    VmSession* session_ = nullptr;
    Array<Request> requests_;
    Array<ModuleStops> modules_;
    const VmLinkedModule* link_ = nullptr; // 고른 표의 모듈(견주기만 한다 — 놓은 모듈일 수 있다)
    uint64 generation_ = 0;                // 그 모듈의 링크 번호
    uint64 revision_ = 1;                  // 모듈 구성의 번호
    // 마지막 식의 결과다(버퍼는 참조 하나씩 쥔다).
    Array<uint64> evaluated_;
    Array<VmBuffer*> evaluatedBuffers_;
    uint32 stops_ = NoBytecodeIndex; // 고른 표의 번호(표를 만들지 못했으면 NoBytecodeIndex)
    uint64 current_ = 0;             // 지금 실행의 번호
    // 진행하던 step(Continue면 없음)과 그 실행·깊이다.
    VmStopAction step_ = VmStopAction::Continue;
    uint64 stepExecution_ = 0;
    uint32 stepDepth_ = 0;
    platform::Atomic<bool> pause_{false};
    bool stopOnFault_ = true;
    bool inside_ = false; // OnStopped 안(식을 평가하는 중첩 실행은 멈추지 않는다)
};

} // namespace rocks::sparks
