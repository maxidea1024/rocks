#include <SparksVm/Opcode.h>
#include <SparksVm/VmDebugger.h>
#include <SparksVm/VmSession.h>

// VM 디버거다(Docs/Design/SparksDebugger.ko.md 4절): 정지 자리 표, 정지 판정, step의 실행 추적,
// 멈춘 stack 읽기. 실행이 부르는 자리는 VmDispatch.cpp(명령
// loop)·Vm.cpp(시작·fault)·VmSessionAsync.cpp (정지·재개)다.
namespace rocks::sparks {

namespace {

constexpr uint32 VmStopWordBits = 64;
// 식 하나가 쓸 수 있는 명령 수와, 멈춘 자리에서 더 들어갈 수 있는 호출 깊이다.
constexpr uint64 VmProbeInstructions = 1'000'000;
constexpr uint32 VmProbeCallDepth = 64;

// function의 문장 구간 [first, last)이다(문장은 단어 번호 순이다).
struct VmStatementRange {
    usize first = 0;
    usize last = 0;
};

usize VmFirstStatementAt(const BytecodeModule& module, uint32 word) noexcept {
    usize low = 0;
    usize high = module.statements.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (module.statements[middle].word < word) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low;
}

VmStatementRange VmStatementsOf(const BytecodeModule& module,
                                const BytecodeFunction& function) noexcept {
    VmStatementRange range;
    range.first = VmFirstStatementAt(module, function.firstWord);
    range.last = VmFirstStatementAt(module, function.firstWord + function.wordCount);
    return range;
}

bool VmCovers(const BytecodeFunction& function, uint32 line) noexcept {
    return function.firstLine != 0 && line >= function.firstLine && line <= function.lastLine;
}

// 명령 word의 원문 위치다. 문장의 첫 명령이면 문장의 첫 글자다.
BytecodeLocation VmLocationOf(const BytecodeModule& module, uint32 word) noexcept {
    BytecodeLocation location;
    const usize at = VmFirstStatementAt(module, word);
    if (at < module.statements.Size() && module.statements[at].word == word) {
        location.line = module.statements[at].line;
        location.column = module.statements[at].column;
    } else if (word < module.locations.Size()) {
        location = module.locations[word];
    }

    return location;
}

void VmSetStopBit(Array<uint64>& bits, uint32 word) noexcept {
    bits[word / VmStopWordBits] |= uint64(1) << (word % VmStopWordBits);
}

// line을 덮는 함수마다 그 줄의 첫 문장이다(한 줄에 함수 둘이면 둘 다, 한 줄에 문장 둘이면 첫
// 문장만). 같은 문장이 여러 자리에 놓였으면 자리마다 visit(statement, first)를 부르고 first는 그
// 문장의 첫 자리에서 참이다.
template <typename Visit>
void VmForEachBreakpointStatement(const BytecodeModule& module, uint32 line,
                                  Visit&& visit) noexcept {
    for (const BytecodeFunction& function : module.functions) {
        if (!VmCovers(function, line)) {
            continue;
        }

        const VmStatementRange range = VmStatementsOf(module, function);
        uint32 column = 0;
        for (usize at = range.first; at < range.last; ++at) {
            const BytecodeStatement& statement = module.statements[at];
            if (statement.line == line && (column == 0 || statement.column < column)) {
                column = statement.column;
            }
        }

        bool first = true;
        for (usize at = range.first; at < range.last; ++at) {
            const BytecodeStatement& statement = module.statements[at];
            if (statement.line == line && statement.column == column) {
                visit(statement, first);
                first = false;
            }
        }
    }
}

} // namespace

Result<void> VmBreakpointPlaces(const BytecodeModule& module, uint32 line,
                                Array<BytecodeLocation>& out) noexcept {
    out.Clear();
    const uint32 matched = VmBreakpointLine(module, line);
    if (matched == 0) {
        return Result<void>::Success();
    }

    Result<void> added = Result<void>::Success();
    VmForEachBreakpointStatement(
        module, matched, [&](const BytecodeStatement& statement, bool first) noexcept {
            if (first && added) {
                added = out.TryPushBack(BytecodeLocation{statement.line, statement.column});
            }
        });
    return added;
}

uint32 VmBreakpointLine(const BytecodeModule& module, uint32 line) noexcept {
    // 가장 좁은 함수를 고른다: class 본문(`$init`) 안의 메서드면 메서드다.
    const BytecodeFunction* best = nullptr;
    for (const BytecodeFunction& function : module.functions) {
        if (VmCovers(function, line) && (best == nullptr || function.lastLine - function.firstLine <
                                                                best->lastLine - best->firstLine)) {
            best = &function;
        }
    }

    if (best == nullptr) {
        return 0;
    }

    uint32 matched = 0;
    const VmStatementRange range = VmStatementsOf(module, *best);
    for (usize at = range.first; at < range.last; ++at) {
        const uint32 start = module.statements[at].line;
        if (start >= line && (matched == 0 || start < matched)) {
            matched = start;
        }
    }

    return matched;
}

// ---- 붙이기 ----

VmDebugger::VmDebugger(Allocator& allocator, VmDebugClient& client) noexcept
    : allocator_(&allocator), client_(&client), requests_(allocator), modules_(allocator),
      evaluated_(allocator), evaluatedBuffers_(allocator) {
}

VmDebugger::~VmDebugger() noexcept {
    static_cast<void>(Detach());
}

Result<void> VmDebugger::Attach(VmSession& session) noexcept {
#if ROCKS_BUILD_RELEASE
    static_cast<void>(session);
    return Result<void>::Failure(ErrorCode::Unsupported);
#else
    if (session_ != nullptr || session.execution_.debugger_ != nullptr ||
        session.execution_.running_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    session_ = &session;
    session.execution_.debugger_ = this;
    ForgetModules();
    step_ = VmStopAction::Continue;
    pause_.Store<platform::MemoryOrder::Relaxed>(false);
    return Result<void>::Success();
#endif
}

bool VmDebugger::Detach() noexcept {
    if (session_ == nullptr) {
        return true;
    }

    if (session_->execution_.running_) {
        return false;
    }

    session_->execution_.debugger_ = nullptr;
    session_ = nullptr;
    step_ = VmStopAction::Continue;
    ForgetModules();
    return true;
}

// ---- breakpoint ----

Result<void> VmDebugger::SetBreakpoints(StringView path, Span<const uint32> lines,
                                        Span<uint32> matched) noexcept {
    if (matched.Size() < lines.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 새 요청을 다 만든 뒤에 이전 것과 바꾼다(실패하면 이전 요청이 남는다).
    usize found = requests_.Size();
    for (usize at = 0; at < requests_.Size(); ++at) {
        found = requests_[at].path.View() == path ? at : found;
    }

    if (!lines.IsEmpty()) {
        Request request(*allocator_);
        if (auto copied = request.path.TryAssign(path); !copied) {
            return copied;
        }

        if (auto copied = request.lines.TryAppend(lines); !copied) {
            return copied;
        }

        if (found < requests_.Size()) {
            requests_[found] = Move(request);
        } else if (auto pushed = requests_.TryPushBack(Move(request)); !pushed) {
            return pushed;
        }
    } else if (found < requests_.Size()) {
        static_cast<void>(requests_.TryRemoveAt(found));
    }

    const BytecodeModule* module = nullptr;
    if (session_ != nullptr) {
        for (const VmLinkedModule* link : session_->Modules()) {
            const BytecodeModule& code = link->Module();
            if (code.path != NoBytecodeIndex && code.String(code.path) == path) {
                module = &code;
            }
        }
    }

    for (usize at = 0; at < lines.Size(); ++at) {
        matched[at] = module == nullptr ? 0 : VmBreakpointLine(*module, lines[at]);
    }

    ForgetModules();
    return Result<void>::Success();
}

void VmDebugger::ClearBreakpoints() noexcept {
    requests_.Clear();
    ForgetModules();
}

void VmDebugger::Mark(const BytecodeModule& module, ModuleStops& stops) const noexcept {
    if (module.path == NoBytecodeIndex) {
        return;
    }

    const StringView path = module.String(module.path);
    for (const Request& request : requests_) {
        if (request.path.View() != path) {
            continue;
        }

        for (const uint32 line : request.lines) {
            const uint32 matched = VmBreakpointLine(module, line);
            if (matched == 0) {
                continue;
            }

            VmForEachBreakpointStatement(
                module, matched, [&stops](const BytecodeStatement& statement, bool) noexcept {
                    VmSetStopBit(stops.breakpoints, statement.word);
                });
        }
    }
}

Result<uint32> VmDebugger::Build(const VmLinkedModule& link) noexcept {
    const BytecodeModule& module = link.Module();
    const usize words = (module.words.Size() + VmStopWordBits - 1) / VmStopWordBits;
    ModuleStops stops(*allocator_);
    stops.link = &link;
    stops.generation = link.generation_;
    if (auto resized = stops.statements.TryResize(words); !resized) {
        return Result<uint32>::Failure(resized.Error());
    }

    if (auto resized = stops.breakpoints.TryResize(words); !resized) {
        return Result<uint32>::Failure(resized.Error());
    }

    for (const BytecodeStatement& statement : module.statements) {
        VmSetStopBit(stops.statements, statement.word);
    }

    Mark(module, stops);
    if (auto pushed = modules_.TryPushBack(Move(stops)); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    return Result<uint32>::Success(static_cast<uint32>(modules_.Size() - 1));
}

void VmDebugger::Select(const VmLinkedModule& link) noexcept {
    link_ = &link;
    generation_ = link.generation_;
    stops_ = NoBytecodeIndex;
    for (uint32 at = 0; at < modules_.Size(); ++at) {
        if (modules_[at].link == &link && modules_[at].generation == link.generation_) {
            stops_ = at;
            return;
        }
    }

    auto built = Build(link);
    if (!built) {
        client_->OnModuleUnavailable(link, built.Error());
        return;
    }

    stops_ = built.Value();
}

void VmDebugger::ForgetModule(const VmLinkedModule& link) noexcept {
    for (usize at = modules_.Size(); at > 0; --at) {
        if (modules_[at - 1].link == &link) {
            static_cast<void>(modules_.TryRemoveAt(at - 1)); // 줄이기는 실패하지 않는다
        }
    }

    // 고른 표의 번호가 밀렸을 수 있다. 다음 명령이 다시 고른다.
    link_ = nullptr;
    generation_ = 0;
    stops_ = NoBytecodeIndex;
}

void VmDebugger::ForgetModules() noexcept {
    modules_.Clear();
    link_ = nullptr;
    generation_ = 0;
    stops_ = NoBytecodeIndex;
}

// ---- 정지 ----

bool VmDebugger::Stoppable(const VmExecution& execution) const noexcept {
    // 식 평가 중이거나 초기값 캡처 중(this 없는 임시 실행 — ScriptRuntime 9절)이거나 reload가 새
    // 필드의 초기값을 얻는 임시 실행이면 멈추지 않는다. 뒤의 둘은 session을 고치는 도중이다.
    return !inside_ && !execution.HostCallsBlocked() && session_->staging_.module == nullptr;
}

void VmDebugger::Reached(VmExecution& execution, uint32 at) noexcept {
    if (!Stoppable(execution)) {
        return;
    }

    const uint32 depth = execution.depthBase_ + static_cast<uint32>(execution.frames_.Size());
    if (Bit(modules_[stops_].breakpoints, at) &&
        Stop(execution, VmStopReason::Breakpoint, VmFaultKind::None, at) != VmStopAction::Ignore) {
        return;
    }

    const bool stepped =
        current_ == stepExecution_ && (step_ == VmStopAction::StepInto ||
                                       (step_ == VmStopAction::StepOver && depth <= stepDepth_) ||
                                       (step_ == VmStopAction::StepOut && depth < stepDepth_));
    if (stepped &&
        Stop(execution, VmStopReason::Step, VmFaultKind::None, at) != VmStopAction::Ignore) {
        return;
    }

    if (pause_.Load<platform::MemoryOrder::Acquire>()) {
        static_cast<void>(Stop(execution, VmStopReason::Pause, VmFaultKind::None, at));
    }
}

void VmDebugger::Fault(VmExecution& execution, VmFaultKind kind, uint32 at) noexcept {
    if (!stopOnFault_ || !Stoppable(execution)) {
        return;
    }

    // fault의 자리가 맨 위 frame의 자리다(명령 상한처럼 명령 앞에 오지 못한 fault도).
    execution.frames_[execution.frames_.Size() - 1].pc = at;

    static_cast<void>(Stop(execution, VmStopReason::Fault, kind, at));
}

VmStopAction VmDebugger::Stop(VmExecution& execution, VmStopReason reason, VmFaultKind fault,
                              uint32 at) noexcept {
    const VmExecution::Frame& frame = execution.frames_[execution.frames_.Size() - 1];
    const BytecodeModule& module = frame.link->Module();
    const uint32 depth = execution.depthBase_ + static_cast<uint32>(execution.frames_.Size());
    VmStop stop;
    stop.reason = reason;
    stop.fault = fault;
    stop.module = frame.link;
    stop.function = frame.function;
    stop.address = at - module.functions[frame.function].firstWord;
    stop.location = VmLocationOf(module, at);
    // 멈추면 pause 요청은 이루어진 것이다. 멈추지 않은 것이면(Ignore) 요청을 되돌린다.
    const bool paused = pause_.Exchange<platform::MemoryOrder::AcquireRelease>(false);
    inside_ = true;
    const VmStopAction action = client_->OnStopped(*this, stop);
    ReleaseEvaluated();
    inside_ = false;
    if (action == VmStopAction::Ignore) {
        if (paused) {
            pause_.Store<platform::MemoryOrder::Release>(true);
        }

        return action;
    }

    step_ = action;
    stepExecution_ = current_;
    stepDepth_ = depth;
    return action;
}

// ---- 실행 조각 ----

uint64 VmDebugger::Begin(uint64 execution) noexcept {
    current_ = execution != 0 ? execution : ++session_->debugExecutions_;
    return current_;
}

uint64 VmDebugger::Split(uint32 depth) noexcept {
    const uint64 child = ++session_->debugExecutions_;
    if (stepExecution_ == current_ && stepDepth_ > depth) {
        stepExecution_ = child;
    }

    return child;
}

void VmDebugger::Finish(uint64 execution, uint64 next) noexcept {
    if (execution == 0 || stepExecution_ != execution) {
        return;
    }

    stepExecution_ = next;
    if (next == 0) {
        step_ = VmStopAction::Continue;
    }
}

// ---- 식 ----

const VmLinkedModule* VmDebugger::FrameModule(uint32 stack, uint32 frame) const noexcept {
    StackView view;
    usize index = 0;
    return FindFrame(stack, frame, view, index) ? view.frames[index].link : nullptr;
}

Result<void> VmDebugger::LinkProbe(uint32 stack, uint32 frame, const BytecodeModule& code,
                                   VmLinkedModule& out, StringBuilderBase& reason) const noexcept {
    StackView view;
    usize index = 0;
    if (!FindFrame(stack, frame, view, index)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (code.functions.Size() != 1) {
        reason.Append("This is not a debugger expression");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 멈춘 함수의 모듈을 이름이 같은 다른 revision보다 먼저 쓴다.
    const VmLinkedModule* const stopped = view.frames[index].link;
    const BytecodeModule& running = stopped->Module();
    Array<const VmLinkedModule*> targets(*allocator_);
    if (auto pushed = targets.TryPushBack(stopped); !pushed) {
        return pushed;
    }

    for (const VmLinkedModule* module : session_->Modules()) {
        const BytecodeModule& other = module->Module();
        const bool same = module == stopped ||
                          (other.path != NoBytecodeIndex && running.path != NoBytecodeIndex &&
                           other.String(other.path) == running.String(running.path));
        if (same) {
            continue;
        }

        if (auto pushed = targets.TryPushBack(module); !pushed) {
            return pushed;
        }
    }

    if (auto linked = LinkModule(code, stopped->Host(), out, reason); !linked) {
        return linked;
    }

    VmLinkedModule* const modules[] = {&out};
    return LinkImports(modules, targets.View(), reason);
}

Result<void> VmDebugger::Evaluate(uint32 stack, uint32 frame, const VmLinkedModule& probe,
                                  VmDebugResult& out, StringBuilderBase& reason) noexcept {
    out = VmDebugResult();
    ReleaseEvaluated();
    if (!inside_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    StackView view;
    usize index = 0;
    if (!FindFrame(stack, frame, view, index)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 매개변수마다 이름과 모양이 같은 지역의 값을 옮긴다. 이름이 겹치면 안쪽 블록의 것이 뒤에 있다.
    const BytecodeModule& code = probe.Module();
    const BytecodeFunction& function = code.functions[0];
    const BytecodeModule& running = view.frames[index].link->Module();
    Array<uint64> scalars(*allocator_);
    Array<uint64> refs(*allocator_);
    Array<VmBuffer*> buffers(*allocator_);
    if (!scalars.TryResize(function.parameters[static_cast<uint32>(BytecodeBank::Scalar)]) ||
        !refs.TryResize(function.parameters[static_cast<uint32>(BytecodeBank::Ref)]) ||
        !buffers.TryResize(function.parameters[static_cast<uint32>(BytecodeBank::Buf)])) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const BytecodeLocal* result = nullptr;
    for (const BytecodeLocal& parameter : code.locals) {
        const StringView name = code.String(parameter.name);
        if ((parameter.flags & BytecodeLocalParameter) == 0) {
            result = name == VmResultLocal ? &parameter : result;
            continue;
        }

        const BytecodeLocal* found = nullptr;
        for (const BytecodeLocal& local : running.locals) {
            if (Covers(view, index, local) && running.String(local.name) == name &&
                running.String(local.type) == code.String(parameter.type) &&
                local.bank == parameter.bank && local.slots == parameter.slots) {
                found = &local;
            }
        }

        const usize size = parameter.bank == BytecodeBank::Buf   ? buffers.Size()
                           : parameter.bank == BytecodeBank::Ref ? refs.Size()
                                                                 : scalars.Size();
        if (found == nullptr || !Available(view, index, *found) ||
            usize(parameter.first) + parameter.slots > size) {
            reason.AppendFormat("The value of '{}' is not available here", name);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const usize from = SlotOf(view.frames[index], *found);
        for (usize slot = 0; slot < parameter.slots; ++slot) {
            if (parameter.bank == BytecodeBank::Buf) {
                buffers[parameter.first + slot] = view.buffers[from + slot];
            } else if (parameter.bank == BytecodeBank::Ref) {
                refs[parameter.first + slot] = view.refs[from + slot];
            } else {
                scalars[parameter.first + slot] = view.scalars[from + slot];
            }
        }
    }

    if (result == nullptr) {
        reason.Append("This is not a debugger expression");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 게임이 이어 쓸 상태를 두었다가 되돌린다: 예산, 로그. Random은 따로 둔 stream에서 뽑는다
    // (CurrentRandom). 아직 seed를 받지 않은 stream이면 host에 묻지 않고 0에서 시작한다. 묻는 일이
    // World의 seed 순번을 올리기 때문이다.
    VmExecution& execution = session_->execution_;
    VmLimits limits = *execution.hostLimits_;
    limits.instructions = VmProbeInstructions;
    limits.callDepth =
        execution.depthBase_ + static_cast<uint32>(execution.frames_.Size()) + VmProbeCallDepth;
    const uint64 steps = 0;
    const VmLimits* const gameLimits = execution.hostLimits_;
    const uint64* const gameSteps = execution.runSteps_;
    const uint64 gameNestedSteps = execution.nestedSteps_;
    const uint32 instance = session_->currentInstance_;
    if (stack != 0) {
        // 정지해 있는 실행은 그 실행의 instance로 계산한다.
        session_->currentInstance_ = session_->suspended_[stack - 1].instance;
    }

    const uint32 current = session_->currentInstance_;
    const bool owned =
        current < session_->instances_.Size() && session_->instances_[current].attached;
    const bool seeded =
        owned ? session_->instances_[current].randomSeeded : session_->randomSeeded_;
    session_->probeRandom_ = !seeded ? RandomStream(0)
                             : owned ? session_->instances_[current].random
                                     : session_->random_;
    session_->probing_ = true;
    const usize logs = execution.logs_.Size();
    const usize logText = execution.logText_.Size();
    const uint32 droppedLogs = execution.droppedLogs_;
    execution.hostLimits_ = &limits;
    execution.runSteps_ = &steps;
    execution.nestedSteps_ = 0;
    auto called = execution.CallNested(probe, 0, scalars.View(), refs.View(), buffers.View());
    execution.hostLimits_ = gameLimits;
    execution.runSteps_ = gameSteps;
    execution.nestedSteps_ = gameNestedSteps;
    session_->probing_ = false;
    session_->currentInstance_ = instance;
    while (execution.logs_.Size() > logs) {
        static_cast<void>(execution.logs_.TryPopBack());
    }

    static_cast<void>(execution.logText_.TryResize(logText)); // 축소는 실패하지 않는다
    execution.droppedLogs_ = droppedLogs;
    if (!called) {
        return Result<void>::Failure(called.Error());
    }

    if (called.Value().outcome != VmOutcome::Returned) {
        reason.AppendFormat("The expression stopped with {}",
                            VmFaultKindName(called.Value().fault.kind));
        execution.ReleaseReturned();
        execution.returned_.Clear();
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 결과를 옮겨 둔다. 바깥 실행의 반환 자리는 비운다.
    const bool copied = evaluated_.TryAppend(execution.returned_.View()) &&
                        evaluatedBuffers_.TryReserve(execution.returnedBuffers_.Size());
    if (copied) {
        for (VmBuffer* buffer : execution.returnedBuffers_) {
            execution.Retain(buffer);
            static_cast<void>(evaluatedBuffers_.TryPushBack(buffer)); // 자리는 위에서 잡았다
        }
    }

    execution.ReleaseReturned();
    execution.returned_.Clear();
    if (!copied) {
        ReleaseEvaluated();
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    out.type = code.String(result->type);
    out.bank = result->bank;
    out.values = evaluated_.View();
    out.buffers = evaluatedBuffers_.View();
    return Result<void>::Success();
}

void VmDebugger::ReleaseEvaluated() noexcept {
    for (VmBuffer* buffer : evaluatedBuffers_) {
        session_->execution_.Release(buffer);
    }

    evaluated_.Clear();
    evaluatedBuffers_.Clear();
}

// ---- 읽기 ----

bool VmDebugger::ViewStack(uint32 stack, uint32 part, StackView& out) const noexcept {
    if (session_ == nullptr) {
        return false;
    }

    VmExecution& execution = session_->execution_;
    if (stack != 0) {
        const uint32 at = stack - 1;
        if (part != 0 || at >= session_->suspended_.Size() || !session_->suspended_[at].live) {
            return false;
        }

        VmSession::Suspended& entry = session_->suspended_[at];
        for (usize frame = 0; frame < entry.frames.Size(); ++frame) {
            // 정지 뒤 다시 링크한 모듈의 실행은 재개 때 취소된다(옛 주소를 새 모듈로 읽지 않는다).
            const VmLinkedModule* link = entry.frames[frame].link;
            if (!link->Linked() || link->generation_ != entry.generations[frame]) {
                return false;
            }
        }

        out.frames = entry.frames.View();
        out.scalars = Span<uint64>(entry.scalars.Data(), entry.scalars.Size());
        out.refs = Span<uint64>(entry.refs.Data(), entry.refs.Size());
        out.buffers = Span<VmBuffer*>(entry.buffers.Data(), entry.buffers.Size());
        out.running = false;
        return true;
    }

    if (part > execution.nestedDepth_) {
        return false;
    }

    if (part == 0) {
        out.frames = execution.frames_.View();
        out.scalars = Span<uint64>(execution.scalars_.Data(), execution.scalars_.Size());
        out.refs = Span<uint64>(execution.refs_.Data(), execution.refs_.Size());
        out.buffers = Span<VmBuffer*>(execution.buffers_.Data(), execution.buffers_.Size());
    } else {
        // 중첩 진입의 바깥 stack이다(안쪽부터).
        VmExecution::NestedStacks& outer = execution.nestedStacks_[execution.nestedDepth_ - part];
        out.frames = outer.frames.View();
        out.scalars = Span<uint64>(outer.scalars.Data(), outer.scalars.Size());
        out.refs = Span<uint64>(outer.refs.Data(), outer.refs.Size());
        out.buffers = Span<VmBuffer*>(outer.buffers.Data(), outer.buffers.Size());
    }

    out.running = true;
    return true;
}

bool VmDebugger::FindFrame(uint32 stack, uint32 frame, StackView& out,
                           usize& index) const noexcept {
    usize skip = frame;
    for (uint32 part = 0; ViewStack(stack, part, out); ++part) {
        if (skip < out.frames.Size()) {
            index = out.frames.Size() - 1 - skip;
            return true;
        }

        skip -= out.frames.Size();
    }

    return false;
}

uint32 VmDebugger::WordOf(const StackView& view, usize index) noexcept {
    const VmExecution::Frame& frame = view.frames[index];
    if (view.running && index + 1 == view.frames.Size()) {
        return frame.pc; // 명령 앞마다 적었다(VmExecution::Run)
    }

    // pc는 돌아와서 실행할 명령이다. 호출·AWAIT는 그 앞 명령(EXTRA가 붙었으면 하나 더 앞)이다.
    const BytecodeModule& module = frame.link->Module();
    const uint32 first = module.functions[frame.function].firstWord;
    uint32 word = frame.pc > first ? frame.pc - 1 : first;
    if (word > first && DecodeOpcode(module.words[word]) == Opcode::Extra) {
        --word;
    }

    return word;
}

Result<void> VmDebugger::Suspended(Array<VmDebugExecution>& out) const noexcept {
    out.Clear();
    if (session_ == nullptr) {
        return Result<void>::Success();
    }

    for (uint32 at = 0; at < session_->suspended_.Size(); ++at) {
        StackView view;
        if (!ViewStack(at + 1, 0, view)) {
            continue;
        }

        const uint32 instance = session_->suspended_[at].instance;
        VmDebugExecution execution;
        execution.stack = at + 1;
        execution.instance =
            instance < session_->instances_.Size() ? session_->instances_[instance].handle : 0;
        if (auto pushed = out.TryPushBack(execution); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> VmDebugger::Frames(uint32 stack, Array<VmDebugFrame>& out) const noexcept {
    out.Clear();
    StackView view;
    if (!ViewStack(stack, 0, view)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    for (uint32 part = 0; ViewStack(stack, part, view); ++part) {
        for (usize index = view.frames.Size(); index > 0; --index) {
            const VmExecution::Frame& entry = view.frames[index - 1];
            const BytecodeModule& module = entry.link->Module();
            const uint32 word = WordOf(view, index - 1);
            StackView outer;
            VmDebugFrame frame;
            frame.module = entry.link;
            frame.function = entry.function;
            frame.address = word - module.functions[entry.function].firstWord;
            frame.location = VmLocationOf(module, word);
            frame.nativeCaller = index == 1 && ViewStack(stack, part + 1, outer);
            if (auto pushed = out.TryPushBack(frame); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> VmDebugger::Locals(uint32 stack, uint32 frame,
                                Array<VmDebugLocal>& out) const noexcept {
    out.Clear();
    StackView view;
    usize index = 0;
    if (!FindFrame(stack, frame, view, index)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const VmExecution::Frame& entry = view.frames[index];
    const BytecodeModule& module = entry.link->Module();
    for (const BytecodeLocal& local : module.locals) {
        if (!Covers(view, index, local)) {
            continue;
        }

        VmDebugLocal value;
        value.name = module.String(local.name);
        value.type = module.String(local.type);
        value.bank = local.bank;
        value.parameter = (local.flags & BytecodeLocalParameter) != 0;
        const usize first = SlotOf(entry, local);
        value.available = Available(view, index, local);
        if (value.available && local.bank == BytecodeBank::Buf) {
            value.buffers = Span<VmBuffer* const>(view.buffers.Data() + first, local.slots);
        } else if (value.available) {
            const Span<uint64> slots =
                local.bank == BytecodeBank::Scalar ? view.scalars : view.refs;
            value.values = Span<const uint64>(slots.Data() + first, local.slots);
        }

        if (auto pushed = out.TryPushBack(value); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

usize VmDebugger::SlotOf(const VmExecution::Frame& frame, const BytecodeLocal& local) noexcept {
    return usize(frame.base[static_cast<uint32>(local.bank)]) + local.first;
}

bool VmDebugger::Covers(const StackView& view, usize index, const BytecodeLocal& local) noexcept {
    const VmExecution::Frame& frame = view.frames[index];
    const uint32 address =
        WordOf(view, index) - frame.link->Module().functions[frame.function].firstWord;
    return local.function == frame.function && address >= local.firstAddress &&
           address < local.endAddress;
}

bool VmDebugger::Available(const StackView& view, usize index,
                           const BytecodeLocal& local) noexcept {
    const uint32 bank = static_cast<uint32>(local.bank);
    const usize first = SlotOf(view.frames[index], local);
    const usize last = first + local.slots;
    const usize size = bank == static_cast<uint32>(BytecodeBank::Buf)   ? view.buffers.Size()
                       : bank == static_cast<uint32>(BytecodeBank::Ref) ? view.refs.Size()
                                                                        : view.scalars.Size();
    // 부른 함수의 창에 든 slot은 그 함수가 바꿨을 수 있다(인자로 옮기며 합친 지역).
    return last <= size &&
           (index + 1 >= view.frames.Size() || last <= view.frames[index + 1].base[bank]);
}

Result<usize> VmDebugger::FindLocal(uint32 stack, uint32 frame, StringView name, bool buffer,
                                    usize slots, StackView& view,
                                    BytecodeBank& bank) const noexcept {
    usize index = 0;
    if (!FindFrame(stack, frame, view, index)) {
        return Result<usize>::Failure(ErrorCode::NotFound);
    }

    const BytecodeModule& module = view.frames[index].link->Module();
    for (const BytecodeLocal& local : module.locals) {
        if (!Covers(view, index, local) || module.String(local.name) != name) {
            continue;
        }

        if (!Available(view, index, local)) {
            return Result<usize>::Failure(ErrorCode::NotFound);
        }

        if ((local.bank == BytecodeBank::Buf) != buffer || local.slots != slots) {
            return Result<usize>::Failure(ErrorCode::InvalidArgument);
        }

        bank = local.bank;
        return Result<usize>::Success(SlotOf(view.frames[index], local));
    }

    return Result<usize>::Failure(ErrorCode::NotFound);
}

bool VmDebugger::Held(const StackView& view, usize slot) noexcept {
    for (const VmExecution::Frame& frame : view.frames) {
        const BytecodeFunction& function = frame.link->Module().functions[frame.function];
        const usize first =
            usize(frame.base[static_cast<uint32>(BytecodeBank::Ref)]) + function.heldFirst;
        if (slot >= first && slot < first + function.heldCount) {
            return true;
        }
    }

    return false;
}

Result<void> VmDebugger::SetLocal(uint32 stack, uint32 frame, StringView name,
                                  Span<const uint64> values) noexcept {
    StackView view;
    BytecodeBank bank = BytecodeBank::Scalar;
    auto found = FindLocal(stack, frame, name, false, values.Size(), view, bank);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (bank == BytecodeBank::Ref && Held(view, found.Value())) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const Span<uint64> slots = bank == BytecodeBank::Scalar ? view.scalars : view.refs;
    for (usize at = 0; at < values.Size(); ++at) {
        slots[found.Value() + at] = values[at];
    }

    return Result<void>::Success();
}

Result<void> VmDebugger::SetLocalBuffer(uint32 stack, uint32 frame, StringView name,
                                        VmBuffer* value) noexcept {
    StackView view;
    BytecodeBank bank = BytecodeBank::Buf;
    auto found = FindLocal(stack, frame, name, true, 1, view, bank);
    if (!found) {
        if (session_ != nullptr) {
            session_->execution_.Release(value);
        }

        return Result<void>::Failure(found.Error());
    }

    VmBuffer* const previous = view.buffers[found.Value()];
    view.buffers[found.Value()] = value;
    session_->execution_.Release(previous);
    return Result<void>::Success();
}

} // namespace rocks::sparks
