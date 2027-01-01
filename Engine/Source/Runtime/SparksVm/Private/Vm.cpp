#include <SparksVm/Vm.h>
#include <SparksVm/VmDebugger.h>
#include <SparksVm/VmSession.h>

#include <Platform/FloatingPointEnvironment.h>
#include <Platform/Memory.h>

// Sparks VM 실행 문맥의 수명·frame·값 버퍼 관리다(Docs/Design/SparksVm.ko.md 2절, LC5a·LC5b).
// dispatch 루프는 VmDispatch.cpp, TOSTR 표기는 VmFormat.cpp다.

namespace rocks::sparks {

namespace {

// stack을 늘릴 때의 최소 배수다(호출마다 재할당하지 않게).
constexpr usize VmStackGrowthFactor = 2;

// 버퍼 내용의 정렬 단위(slot 크기)다.
constexpr uint64 VmPayloadAlignment = 8;

} // namespace

const char* VmFaultKindName(VmFaultKind kind) noexcept {
    switch (kind) {
    case VmFaultKind::None:
        return "None";
    case VmFaultKind::IndexOutOfRange:
        return "IndexOutOfRange";
    case VmFaultKind::IntegerOverflow:
        return "IntegerOverflow";
    case VmFaultKind::DivideByZero:
        return "DivideByZero";
    case VmFaultKind::NonFinite:
        return "NonFinite";
    case VmFaultKind::BudgetExceeded:
        return "BudgetExceeded";
    case VmFaultKind::CascadeLimit:
        return "CascadeLimit";
    case VmFaultKind::AssertFailed:
        return "AssertFailed";
    case VmFaultKind::ContractViolation:
        return "ContractViolation";
    case VmFaultKind::Unreachable:
        return "Unreachable";
    case VmFaultKind::HookTryFailed:
        return "HookTryFailed";
    case VmFaultKind::StrippedCode:
        return "StrippedCode";
    case VmFaultKind::ClockStopped:
        return "ClockStopped";
    case VmFaultKind::EditRefused:
        return "EditRefused";
    }

    return "?";
}

StringView VmScriptErrorName(VmScriptError error) noexcept {
    switch (error) {
    case VmScriptError::NotFound:
        return "NotFound";
    case VmScriptError::InvalidArgument:
        return "InvalidArgument";
    case VmScriptError::LoadFailed:
        return "LoadFailed";
    case VmScriptError::SpawnFailed:
        return "SpawnFailed";
    case VmScriptError::NotAuthority:
        return "NotAuthority";
    case VmScriptError::AlreadyTraveling:
        return "AlreadyTraveling";
    case VmScriptError::ModuleUnloading:
        return "ModuleUnloading";
    case VmScriptError::Unsupported:
        return "Unsupported";
    case VmScriptError::Busy:
        return "Busy";
    case VmScriptError::Failed:
        return "Failed";
    }

    return {};
}

VmExecution::VmExecution(Allocator& allocator) noexcept
    : allocator_(&allocator), scalars_(allocator), refs_(allocator), buffers_(allocator),
      frames_(allocator), returned_(allocator), returnedBuffers_(allocator),
      nestedStacks_(allocator), logs_(allocator), logText_(allocator) {
}

VmExecution::~VmExecution() noexcept {
    Unwind();
    ReleaseReturned();
}

Result<VmCallResult> VmExecution::Call(const VmLinkedModule& linked, uint32 function,
                                       Span<const uint64> scalars, Span<const uint64> refs,
                                       Span<VmBuffer* const> buffers,
                                       const VmLimits& limits) noexcept {
    if (running_ || !linked.Linked() || !linked.ImportsLinked()) {
        return Result<VmCallResult>::Failure(ErrorCode::InvalidArgument);
    }

    const BytecodeModule& module = linked.Module();
    if (function >= module.functions.Size()) {
        return Result<VmCallResult>::Failure(ErrorCode::InvalidArgument);
    }

    const BytecodeFunction& entry = module.functions[function];
    const uint32 scalarBank = static_cast<uint32>(BytecodeBank::Scalar);
    const uint32 refBank = static_cast<uint32>(BytecodeBank::Ref);
    const uint32 bufBank = static_cast<uint32>(BytecodeBank::Buf);
    if (scalars.Size() != entry.parameters[scalarBank] ||
        refs.Size() != entry.parameters[refBank] || buffers.Size() != entry.parameters[bufBank]) {
        return Result<VmCallResult>::Failure(ErrorCode::InvalidArgument);
    }

    // 인자는 이전 호출의 반환(ReturnedSlots·ReturnedBuffers)을 가리킬 수 있다: 버퍼 인자를 먼저
    // 붙잡고 값을 stack에 복사한 뒤에 이전 반환을 놓는다.
    for (VmBuffer* buffer : buffers) {
        Retain(buffer);
    }

    Unwind();
    depthBase_ = 0;
    if (!keepLogs_) {
        logs_.Clear();
        logText_.Clear();
        droppedLogs_ = 0;
    }
    random_.Seed(limits.randomSeed);
    module_ = &module;
    link_ = &linked;
    scalars_.Clear();
    refs_.Clear();
    buffers_.Clear();
    const uint32 base[BytecodeBankCount] = {};
    if (auto pushed = PushFrame(linked, function, base); !pushed) {
        for (VmBuffer* buffer : buffers) {
            Release(buffer);
        }

        Unwind();
        return Result<VmCallResult>::Failure(pushed.Error());
    }

    for (usize index = 0; index < scalars.Size(); ++index) {
        scalars_[index] = scalars[index];
    }

    for (usize index = 0; index < refs.Size(); ++index) {
        refs_[index] = refs[index];
    }

    for (usize index = 0; index < buffers.Size(); ++index) {
        buffers_[index] = buffers[index]; // 위에서 붙잡은 참조
    }

    ReleaseReturned();
    returned_.Clear();

    // 실수 연산은 기대 환경(nearest-even, FTZ·DAZ 끔)에서 한다 — 드라이버·미들웨어가 스레드 환경을
    // 바꿔 놓아도 서버·클라이언트·재시뮬레이션이 같은 결과다(SL 12.5절).
    struct RunJob {
        VmExecution* self;
        const VmLimits* limits;
        Result<VmCallResult> result;
    };
    RunJob job{this, &limits, Result<VmCallResult>::Failure(ErrorCode::InvalidArgument)};
    // 실행 조각 관찰(ScriptRuntime 16장 20.6절 g3-D1): 끝은 시작을 알린 경우에만 session이 낸다.
    if (session_ != nullptr) {
        session_->TraceSegmentBegin(linked, function);
    }

    const uint64 debugExecution = debugger_ != nullptr ? debugger_->Begin(0) : 0;
    running_ = true;
    platform::RunWithDeterministicFloatingPoint(
        [](void* context) noexcept {
            RunJob& run = *static_cast<RunJob*>(context);
            run.result = run.self->Run(*run.limits);
        },
        &job);
    running_ = false;
    hostLimits_ = nullptr;
    runSteps_ = nullptr;
    if (debugger_ != nullptr &&
        (!job.result || job.result.Value().outcome != VmOutcome::Suspended)) {
        debugger_->Finish(debugExecution, 0);
    }

    if (session_ != nullptr) {
        // 실행 중 정한 격리를 맨 바깥 실행이 끝난 지금 적용한다(그 길들의 NoteFault 자리 —
        // ScriptRuntime 33.9절 e10c-D6).
        session_->SettlePendingIsolations();
        session_->TraceSegmentEnd(job.result);
    }

    return static_cast<Result<VmCallResult>&&>(job.result);
}

Result<VmCallResult> VmExecution::CallNested(const VmLinkedModule& linked, uint32 function,
                                             Span<const uint64> scalars, Span<const uint64> refs,
                                             Span<VmBuffer* const> buffers) noexcept {
    using Out = Result<VmCallResult>;
    if (!running_ || hostLimits_ == nullptr || runSteps_ == nullptr || !linked.Linked() ||
        !linked.ImportsLinked()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    const BytecodeModule& module = linked.Module();
    if (function >= module.functions.Size()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    const BytecodeFunction& entry = module.functions[function];
    const uint32 scalarBank = static_cast<uint32>(BytecodeBank::Scalar);
    const uint32 refBank = static_cast<uint32>(BytecodeBank::Ref);
    const uint32 bufBank = static_cast<uint32>(BytecodeBank::Buf);
    if (scalars.Size() != entry.parameters[scalarBank] ||
        refs.Size() != entry.parameters[refBank] || buffers.Size() != entry.parameters[bufBank]) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // 이 깊이의 예비 묶음(처음이면 만든다 — 다음 진입은 같은 용량을 다시 쓴다).
    if (nestedDepth_ >= nestedStacks_.Size()) {
        if (auto pushed = nestedStacks_.TryPushBack(NestedStacks(*allocator_)); !pushed) {
            return Out::Failure(pushed.Error());
        }
    }

    // 바깥 상태를 두고 예비 묶음으로 바꾼다. 바깥 frame 수는 호출 깊이에 더한다.
    NestedStacks& outer = nestedStacks_[nestedDepth_];
    SwapStacks(outer);
    const BytecodeModule* outerModule = module_;
    const VmLinkedModule* outerLink = link_;
    const uint32 outerDepthBase = depthBase_;
    const VmLimits* outerLimits = hostLimits_;
    const uint64* outerSteps = runSteps_;
    const uint64 outerNestedSteps = nestedSteps_;
    VmLimits limits = *outerLimits;
    const uint64 used = *outerSteps + outerNestedSteps;
    limits.instructions = used < outerLimits->instructions ? outerLimits->instructions - used : 0;
    depthBase_ = outerDepthBase + static_cast<uint32>(outer.frames.Size());
    ++nestedDepth_;
    nestedSteps_ = 0;
    module_ = &module;
    link_ = &linked;
    scalars_.Clear();
    refs_.Clear();
    buffers_.Clear(); // 예비 묶음의 Buf slot은 지난 진입의 Unwind가 모두 놓았다
    frames_.Clear();
    for (VmBuffer* buffer : buffers) {
        Retain(buffer);
    }

    Out result = Out::Failure(ErrorCode::InvalidArgument);
    const uint32 base[BytecodeBankCount] = {};
    if (auto pushed = PushFrame(linked, function, base); !pushed) {
        for (VmBuffer* buffer : buffers) {
            Release(buffer);
        }

        result = Out::Failure(pushed.Error());
    } else {
        for (usize index = 0; index < scalars.Size(); ++index) {
            scalars_[index] = scalars[index];
        }

        for (usize index = 0; index < refs.Size(); ++index) {
            refs_[index] = refs[index];
        }

        for (usize index = 0; index < buffers.Size(); ++index) {
            buffers_[index] = buffers[index]; // 위에서 붙잡은 참조
        }

        ReleaseReturned();
        returned_.Clear();
        // 중첩 진입도 호출 깊이를 나눈다(바깥 frame 수가 depthBase_다): host ↔ VM 되부름이 깊이
        // 상한을 넘으면 들어가지 않고 BudgetExceeded다(CALL과 같은 규칙). 중첩 수도 따로 막는다 —
        // 한 겹마다 native frame이 쌓인다(ScriptRuntime 33.9절 e10c-D7).
        const bool tooDeep =
            nestedDepth_ > VmMaxNestedEntries || frames_.Size() + depthBase_ > limits.callDepth;
        result = tooDeep ? MakeFault(VmFaultKind::BudgetExceeded, entry.firstWord, 0) : Run(limits);
    }

    // Run은 모든 끝(반환·fault·ENDEXEC·할당 실패)에서 풀었다 — 정지는 막혀 있다. 남은 것이 없게 한
    // 번 더 푼다.
    Unwind();
    --nestedDepth_;
    SwapStacks(nestedStacks_[nestedDepth_]);
    module_ = outerModule;
    link_ = outerLink;
    depthBase_ = outerDepthBase;
    hostLimits_ = outerLimits;
    runSteps_ = outerSteps;
    nestedSteps_ = outerNestedSteps + (result ? result.Value().steps : 0);
    return result;
}

void VmExecution::SwapStacks(NestedStacks& other) noexcept {
    Array<uint64> scalars = Move(scalars_);
    scalars_ = Move(other.scalars);
    other.scalars = Move(scalars);
    Array<uint64> refs = Move(refs_);
    refs_ = Move(other.refs);
    other.refs = Move(refs);
    Array<VmBuffer*> buffers = Move(buffers_);
    buffers_ = Move(other.buffers);
    other.buffers = Move(buffers);
    Array<Frame> frames = Move(frames_);
    frames_ = Move(other.frames);
    other.frames = Move(frames);
}

Result<void> VmExecution::PushFrame(const VmLinkedModule& linked, uint32 function,
                                    const uint32 (&base)[BytecodeBankCount]) noexcept {
    // 부르는 함수의 frame은 창 base에서 시작한다. 매개변수(창의 앞)는 부르는 쪽이 두었고, 나머지
    // 레지스터는 0·null로 채운다(V2 — 초기화 전 읽기도 정해진 값을 본다). Buf slot에 남은 값(앞선
    // 호출의 창)은 놓는다.
    const BytecodeFunction& entry = linked.Module().functions[function];
    Array<uint64>* stacks[] = {&scalars_, &refs_};
    for (uint32 bank = 0; bank < BytecodeBankCount; ++bank) {
        const usize begin = usize(base[bank]) + entry.parameters[bank];
        const usize end = usize(base[bank]) + entry.frame[bank];
        const bool buffers = bank == static_cast<uint32>(BytecodeBank::Buf);
        const usize size = buffers ? buffers_.Size() : stacks[bank]->Size();
        const usize capacity = buffers ? buffers_.Capacity() : stacks[bank]->Capacity();
        if (end > capacity) {
            const usize grown =
                capacity * VmStackGrowthFactor > end ? capacity * VmStackGrowthFactor : end;
            auto reserved = buffers ? buffers_.TryReserve(grown) : stacks[bank]->TryReserve(grown);
            if (!reserved) {
                return reserved;
            }
        }

        if (end > size) {
            // 늘린 자리는 0·null로 값 초기화된다.
            auto resized = buffers ? buffers_.TryResize(end) : stacks[bank]->TryResize(end);
            if (!resized) {
                return resized;
            }
        }

        if (buffers) {
            ReleaseRange(begin, end);
            continue;
        }

        for (usize at = begin; at < end; ++at) {
            (*stacks[bank])[at] = 0;
        }
    }

    Frame frame;
    frame.link = &linked;
    frame.function = function;
    frame.pc = entry.firstWord;
    for (uint32 bank = 0; bank < BytecodeBankCount; ++bank) {
        frame.base[bank] = base[bank];
    }

    return frames_.TryPushBack(frame);
}

Result<VmCallResult> VmExecution::Continue(const VmLimits& limits) noexcept {
    if (running_ || frames_.IsEmpty()) {
        return Result<VmCallResult>::Failure(ErrorCode::InvalidArgument);
    }

    ReleaseReturned();
    returned_.Clear();
    struct RunJob {
        VmExecution* self;
        const VmLimits* limits;
        Result<VmCallResult> result;
    };
    RunJob job{this, &limits, Result<VmCallResult>::Failure(ErrorCode::InvalidArgument)};
    // 실행 조각 관찰(ScriptRuntime 16장 20.6절 g3-D1): 끝은 시작을 알린 경우에만 session이 낸다.
    if (session_ != nullptr) {
        session_->TraceSegmentBegin(*frames_[0].link, frames_[0].function);
    }

    running_ = true;
    platform::RunWithDeterministicFloatingPoint(
        [](void* context) noexcept {
            RunJob& run = *static_cast<RunJob*>(context);
            run.result = run.self->Run(*run.limits);
        },
        &job);
    running_ = false;
    hostLimits_ = nullptr;
    runSteps_ = nullptr;
    if (session_ != nullptr) {
        // 재개 안에서 정한 격리는 Advance가 조각 끝 정리 뒤에 적용한다(ScriptRuntime 33.9절
        // e10c-D6).
        session_->TraceSegmentEnd(job.result);
    }

    return static_cast<Result<VmCallResult>&&>(job.result);
}

Result<VmCallResult> VmExecution::MakeFault(VmFaultKind kind, uint32 word, uint64 steps) noexcept {
    // fault는 실행 문맥 전체를 끝낸다(V3). 자리는 지금 frame의 함수 안 주소다.
    VmCallResult result;
    result.outcome = VmOutcome::Faulted;
    result.steps = steps;
    result.fault.kind = kind;
    const uint32 function = frames_[frames_.Size() - 1].function;
    result.fault.function = function;
    result.fault.module = link_;
    result.fault.address = word - module_->functions[function].firstWord;
    if (word < module_->locations.Size()) {
        result.fault.location = module_->locations[word];
    }

    // 상한을 넘긴 SETF는 바로 이 fault로 온다.
    if (limitedField_ != NoBytecodeIndex) {
        result.fault.limitedField = limitedField_;
        result.fault.elementLimit = link_->localFields_[limitedField_].elementLimit;
        limitedField_ = NoBytecodeIndex;
    }

    // 디버거는 stack을 풀기 전에 멈춘다(SparksDebugger 4.4절). 결과는 바꾸지 않는다.
    if (debugger_ != nullptr) {
        debugger_->Fault(*this, kind, word);
    }

    Unwind();
    return Result<VmCallResult>::Success(result);
}

void VmExecution::Unwind() noexcept {
    // fault·ENDEXEC·정리: 맨 위 frame부터 held 구간을 뒤에서부터(선언 역순) 멈춘다(SparksRuntime
    // 2.6절). 정상 반환은 컴파일러의 RELEASE가 이미 0으로 두었다.
    for (usize frame = frames_.Size(); frame > 0; --frame) {
        const Frame& entry = frames_[frame - 1];
        ReleaseHeld(*entry.link, entry.function, refs_.Data() + entry.base[1],
                    refs_.Size() - entry.base[1]);
    }

    ReleaseRange(0, buffers_.Size());
    frames_.Clear();
    writtenInPlace_ = nullptr;
}

void VmExecution::ReleaseHeld(const VmLinkedModule& link, uint32 function, uint64* refs,
                              usize available) noexcept {
    const BytecodeFunction& entry = link.Module().functions[function];
    for (uint32 at = entry.heldCount; at > 0; --at) {
        const usize slot = usize(entry.heldFirst) + at - 1;
        if (slot < available && refs[slot] != 0 && link.host_ != nullptr) {
            link.host_->ReleaseHeld(refs[slot]);
        }

        if (slot < available) {
            refs[slot] = 0;
        }
    }
}

void VmExecution::ReleaseRange(usize begin, usize end) noexcept {
    for (usize at = begin; at < end; ++at) {
        VmBuffer* buffer = buffers_[at];
        buffers_[at] = nullptr;
        Release(buffer);
    }
}

void VmExecution::ReleaseReturned() noexcept {
    for (VmBuffer* buffer : returnedBuffers_) {
        Release(buffer);
    }

    returnedBuffers_.Clear();
}

Result<VmBuffer*> VmExecution::NewString(StringView text) noexcept {
    const Allocation allocation = Allocate(VmBufferKind::String, text.ByteCount(), 1, 0);
    if (allocation.error != ErrorCode::None) {
        return Result<VmBuffer*>::Failure(allocation.error);
    }

    if (allocation.fault != VmFaultKind::None) {
        return Result<VmBuffer*>::Failure(ErrorCode::CapacityExceeded);
    }

    platform::MemoryCopy(allocation.buffer->Bytes(), text.Data(), text.ByteCount());
    return Result<VmBuffer*>::Success(allocation.buffer);
}

Result<VmBuffer*> VmExecution::NewTagSet(Span<const uint64> tags) noexcept {
    // 정규형(ScriptRuntime 22절 a-D2): 비지 않고, 0이 없고, 오름차순·중복 없음.
    if (tags.IsEmpty() || tags[0] == 0) {
        return Result<VmBuffer*>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 1; index < tags.Size(); ++index) {
        if (tags[index] <= tags[index - 1]) {
            return Result<VmBuffer*>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const Allocation allocation = Allocate(VmBufferKind::TagSet, tags.Size(), sizeof(uint64), 0);
    if (allocation.error != ErrorCode::None) {
        return Result<VmBuffer*>::Failure(allocation.error);
    }

    if (allocation.fault != VmFaultKind::None) {
        return Result<VmBuffer*>::Failure(ErrorCode::CapacityExceeded);
    }

    // 원소는 Scalar 1 slot(컨테이너와 같은 머리 — 값 같음·크기 계산이 같은 길을 쓴다).
    VmBuffer* buffer = allocation.buffer;
    buffer->valueBank = static_cast<uint8>(BytecodeBank::Scalar);
    buffer->valueSlots = 1;
    platform::MemoryCopy(buffer->Bytes(), tags.Data(), tags.Size() * sizeof(uint64));
    return Result<VmBuffer*>::Success(buffer);
}

bool VmExecution::SetHostValueHooks(VmHostValueRelease release, VmHostValueSame same,
                                    void* context) noexcept {
    if (liveTexts_ != 0) {
        return false;
    }

    hostValueRelease_ = release;
    hostValueSame_ = release == nullptr ? nullptr : same;
    hostValueContext_ = release == nullptr ? nullptr : context;
    return true;
}

Result<VmBuffer*> VmExecution::NewText(uint64 value) noexcept {
    if (hostValueRelease_ == nullptr) {
        return Result<VmBuffer*>::Failure(ErrorCode::WrongContext);
    }

    if (value == 0) {
        return Result<VmBuffer*>::Failure(ErrorCode::InvalidArgument);
    }

    // host 값 1 slot(예산은 머리 + 8 byte — b-D5). 원소 배치는 Scalar 1(논리 크기 계산이 같은 길을
    // 쓴다).
    const Allocation allocation = Allocate(VmBufferKind::Text, 1, sizeof(uint64), 0);
    if (allocation.error != ErrorCode::None) {
        return Result<VmBuffer*>::Failure(allocation.error);
    }

    VmBuffer* buffer = allocation.buffer;
    buffer->valueBank = static_cast<uint8>(BytecodeBank::Scalar);
    buffer->valueSlots = 1;
    reinterpret_cast<uint64*>(buffer->Bytes())[0] = value;
    ++liveTexts_;
    return Result<VmBuffer*>::Success(buffer);
}

Result<VmBuffer*> VmExecution::NewResult(uint64 code, uint8 valueBank,
                                         Span<const uint64> values) noexcept {
    constexpr usize MaxResultSlots = 31; // EXTRA의 5비트 slot 칸(TRY.B — OK와 같다)
    // 넘겨받은 Buf 값 참조는 실패해도 놓는다(소유 이전은 무조건 — 호출자 누수가 없다).
    const auto fail = [&](ErrorCode error) noexcept {
        if (valueBank == static_cast<uint8>(BytecodeBank::Buf)) {
            for (const uint64 slot : values) {
                Release(reinterpret_cast<VmBuffer*>(static_cast<usize>(slot)));
            }
        }

        return Result<VmBuffer*>::Failure(error);
    };
    if (valueBank >= BytecodeBankCount || values.Size() > MaxResultSlots ||
        (code != 0 && !values.IsEmpty())) {
        return fail(ErrorCode::InvalidArgument);
    }

    const bool buffers = valueBank == static_cast<uint8>(BytecodeBank::Buf);
    for (const uint64 slot : values) {
        if (buffers && !VmMayHoldChild(reinterpret_cast<VmBuffer*>(static_cast<usize>(slot)))) {
            return fail(ErrorCode::InvalidArgument);
        }
    }

    const Allocation allocation =
        Allocate(VmBufferKind::Result, uint64(values.Size()) + 1, sizeof(uint64), 0);
    if (allocation.error != ErrorCode::None) {
        return fail(allocation.error);
    }

    if (allocation.fault != VmFaultKind::None) {
        return fail(ErrorCode::CapacityExceeded);
    }

    VmBuffer* result = allocation.buffer;
    result->count = static_cast<uint32>(values.Size() + 1);
    result->valueBank = code == 0 ? valueBank : 0;
    result->valueSlots = static_cast<uint8>(values.Size());
    uint64* slots = reinterpret_cast<uint64*>(result->Bytes());
    slots[0] = code;
    for (usize at = 0; at < values.Size(); ++at) {
        slots[at + 1] = values[at];
        if (buffers) {
            VmHoldChild(result, reinterpret_cast<VmBuffer*>(static_cast<usize>(values[at])));
        }
    }

    return Result<VmBuffer*>::Success(result);
}

Result<VmBuffer*> VmExecution::NewStruct(Span<const uint64> scalars, Span<const uint64> refs,
                                         Span<VmBuffer* const> children) noexcept {
    // 넘겨받은 자식 참조는 실패해도 놓는다(소유 이전은 무조건 — NewResult와 같다).
    const auto fail = [&](ErrorCode error) noexcept {
        for (VmBuffer* child : children) {
            Release(child);
        }

        return Result<VmBuffer*>::Failure(error);
    };
    for (const VmBuffer* child : children) {
        if (!VmMayHoldChild(child)) {
            return fail(ErrorCode::InvalidArgument);
        }
    }

    const uint64 slots = uint64(scalars.Size()) + refs.Size() + children.Size();
    const Allocation allocation = Allocate(VmBufferKind::Struct, slots, sizeof(uint64), 0);
    if (allocation.error != ErrorCode::None) {
        return fail(allocation.error);
    }

    if (allocation.fault != VmFaultKind::None) {
        return fail(ErrorCode::CapacityExceeded);
    }

    // struct 버퍼: count = 전체 slot, capacity = Buf slot 수, indexCapacity = Scalar slot 수(NEWS와
    // 같다).
    VmBuffer* value = allocation.buffer;
    value->count = static_cast<uint32>(slots);
    value->capacity = static_cast<uint32>(children.Size());
    value->indexCapacity = static_cast<uint32>(scalars.Size());
    uint64* target = reinterpret_cast<uint64*>(value->Bytes());
    usize at = 0;
    for (const uint64 slot : scalars) {
        target[at++] = slot;
    }

    for (const uint64 slot : refs) {
        target[at++] = slot;
    }

    for (VmBuffer* child : children) {
        VmHoldChild(value, child);
        target[at++] = static_cast<uint64>(reinterpret_cast<usize>(child));
    }

    return Result<VmBuffer*>::Success(value);
}

bool VmExecution::SetStructChild(VmBuffer* target, uint32 index, VmBuffer* child) noexcept {
    // 자기 자신을 자식으로 두면 순환이라 해제가 끝나지 않는다.
    if (target == nullptr || target->kind != VmBufferKind::Struct || index >= target->capacity ||
        target->references > 1 || child == target || !VmMayHoldChild(child)) {
        Release(child);
        return false;
    }

    uint64& slot =
        reinterpret_cast<uint64*>(target->Bytes())[target->count - target->capacity + index];
    VmBuffer* previous = reinterpret_cast<VmBuffer*>(static_cast<usize>(slot));
    slot = static_cast<uint64>(reinterpret_cast<usize>(child));
    VmHoldChild(target, child);
    Release(previous);
    return true;
}

VmExecution::Allocation VmExecution::Allocate(VmBufferKind kind, uint64 elements,
                                              uint64 elementBytes, uint64 budget) noexcept {
    // 단일 버퍼 상한(원소 수·byte)을 먼저 본다(SparksVm 2.2절).
    if (elements > MaxBufferElements || elementBytes > MaxBufferBytes ||
        elements * elementBytes > MaxBufferBytes) {
        Allocation result;
        result.fault = VmFaultKind::BudgetExceeded;
        return result;
    }

    Allocation result = AllocateBytes(kind, elements * elementBytes, budget);
    if (result.buffer != nullptr) {
        result.buffer->count = static_cast<uint32>(elements);
        result.buffer->capacity = static_cast<uint32>(elements);
    }

    return result;
}

VmExecution::Allocation VmExecution::AllocateBytes(VmBufferKind kind, uint64 payload,
                                                   uint64 budget) noexcept {
    // 단일 버퍼 byte 상한과 실행 문맥의 메모리 예산이다(SparksVm 2.2절).
    Allocation result;
    if (payload > MaxBufferBytes) {
        result.fault = VmFaultKind::BudgetExceeded;
        return result;
    }

    const uint64 aligned =
        (payload + VmPayloadAlignment - 1) / VmPayloadAlignment * VmPayloadAlignment;
    // 예산·ledger는 정해진 머리 크기(VmBufferHeaderBytes)로 센다(플랫폼마다 같은 계수 — AOT도 같은
    // 규칙, SparksVm 4절). 실제 할당은 머리 + 내용이다.
    const uint64 bytes = VmBufferHeaderBytes + aligned;
    if (budget != 0 && liveBytes_ + bytes > budget) {
        result.fault = VmFaultKind::BudgetExceeded;
        return result;
    }

    auto memory =
        allocator_->Allocate(static_cast<usize>(sizeof(VmBuffer) + aligned), alignof(VmBuffer));
    if (!memory) {
        result.error = memory.Error();
        return result;
    }

    VmBuffer* buffer = ::new (memory.Value()) VmBuffer();
    buffer->references = 1;
    buffer->kind = kind;
    buffer->bytes = bytes;
    ++liveBuffers_;
    liveBytes_ += bytes;
    result.buffer = buffer;
    return result;
}

void VmExecution::FreeShell(VmBuffer* buffer) noexcept {
    --liveBuffers_;
    liveBytes_ -= buffer->bytes;
    buffer->~VmBuffer();
    static_cast<void>(allocator_->Deallocate(buffer));
}

void VmExecution::Release(VmBuffer* buffer) noexcept {
    // 0이 된 버퍼를 `next`로 이은 대기 목록에 두고 하나씩 해제한다(할당 없이 — 해제는 실패하지
    // 않는다, 원소 버퍼의 깊이에 재귀하지 않는다). 컨테이너는 원소의 Buf slot(key·값)을 놓는다.
    if (buffer == nullptr || --buffer->references != 0) {
        return;
    }

    buffer->next = nullptr;
    VmBuffer* pending = buffer;
    while (pending != nullptr) {
        VmBuffer* current = pending;
        pending = current->next;
        const bool keys = current->keyBank == static_cast<uint8>(BytecodeBank::Buf);
        const bool values = current->valueBank == static_cast<uint8>(BytecodeBank::Buf);
        const uint64* payload = reinterpret_cast<const uint64*>(current->Bytes());
        // struct는 끝의 capacity slot이, Buf Result는 값 slot(1번부터)이 원소 버퍼다.
        uint32 childFirst = 0;
        uint32 childCount = 0;
        if (current->kind == VmBufferKind::Struct) {
            childFirst = current->count - current->capacity;
            childCount = current->capacity;
        } else if (current->kind == VmBufferKind::Result && values) {
            childFirst = 1;
            childCount = current->count - 1;
        }

        for (uint32 slot = childFirst; slot < childFirst + childCount; ++slot) {
            VmBuffer* child = reinterpret_cast<VmBuffer*>(static_cast<usize>(payload[slot]));
            if (child != nullptr && --child->references == 0) {
                child->next = pending;
                pending = child;
            }
        }

        // Text는 host 값을 hook에 넘긴다(hook이 없으면 만들 수 없었다 — NewText).
        if (current->kind == VmBufferKind::Text) {
            --liveTexts_;
            hostValueRelease_(hostValueContext_, payload[0]);
        }

        if (VmHoldsElements(current->kind) && (keys || values)) {
            const uint32 stride = uint32(current->keySlots) + current->valueSlots;
            const uint64* slots = reinterpret_cast<const uint64*>(current->Bytes());
            for (uint32 element = 0; element < current->count; ++element) {
                for (uint32 slot = 0; slot < stride; ++slot) {
                    const bool owned = slot < current->keySlots ? keys : values;
                    VmBuffer* child = owned ? reinterpret_cast<VmBuffer*>(static_cast<usize>(
                                                  slots[uint64(element) * stride + slot]))
                                            : nullptr;
                    if (child != nullptr && --child->references == 0) {
                        child->next = pending;
                        pending = child;
                    }
                }
            }
        }

        FreeShell(current);
    }
}

} // namespace rocks::sparks
