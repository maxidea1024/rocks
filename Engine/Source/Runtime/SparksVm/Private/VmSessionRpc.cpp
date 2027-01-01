#include <Platform/Memory.h>
#include <SparksVm/VmSession.h>

// 이 기기에서 도는 RPC다(Docs/Design/ScriptRuntime 58장). `CALLRPC`는 발행 큐에 항목을 넣고, 전달할
// 때 본문을 찾아 돌린다. 수신 객체가 아직 시작하지 않았으면 루트 객체마다 순서를 지켜 기다린다.
namespace rocks::sparks {

namespace {

constexpr uint32 RpcScalarBank = static_cast<uint32>(BytecodeBank::Scalar);
constexpr uint32 RpcRefBank = static_cast<uint32>(BytecodeBank::Ref);
constexpr uint32 RpcBufBank = static_cast<uint32>(BytecodeBank::Buf);

// 표시 이름 `[모듈:]Class.Method`의 메서드 이름이다.
StringView MethodOf(StringView name) noexcept {
    usize start = 0;
    for (usize at = 0; at < name.ByteCount(); ++at) {
        start = name.Data()[at] == '.' ? at + 1 : start;
    }

    return StringView(name.Data() + start, name.ByteCount() - start);
}

// function이 className의 method인지다.
bool IsMethod(StringView function, StringView className, StringView method) noexcept {
    return function.ByteCount() == className.ByteCount() + 1 + method.ByteCount() &&
           function.StartsWith(className) && function.Data()[className.ByteCount()] == '.' &&
           function.EndsWith(method);
}

// 반대쪽 빌드에만 있는 본문인지다(SL 14.7절 — 컴파일러가 본문을 FAULT 하나로 바꾼다).
bool IsStripped(const BytecodeModule& module, uint32 function) noexcept {
    const BytecodeFunction& body = module.functions[function];
    if (body.wordCount == 0) {
        return false;
    }

    const uint32 word = module.words[body.firstWord];
    return DecodeOpcode(word) == Opcode::Fault && DecodeAx(word) == BytecodeFaultStripped;
}

// function의 매개변수 slot 수가 이것인지다(refs는 this를 센다). 형태 표기는 글이라 손으로 만든
// bytecode에서는 함수와 어긋날 수 있다.
bool TakesSlots(const BytecodeFunction& function, usize scalars, usize refs,
                usize buffers) noexcept {
    return function.parameters[RpcScalarBank] == scalars &&
           function.parameters[RpcRefBank] == refs && function.parameters[RpcBufBank] == buffers;
}

// 매개변수 at(this 제외 Ref 창의 자리)이 null이면 안 되는지다.
bool IsRequired(const BytecodeRpc& rpc, uint32 at) noexcept {
    constexpr uint32 WordBits = 64;
    return ((rpc.requiredRefs[at / WordBits] >> (at % WordBits)) & 1u) != 0;
}

} // namespace

bool VmSession::FindRpc(uint32 instance, StringView method, RpcEntry& out) const noexcept {
    const VmLinkedModule* modules[MaxBaseDepth] = {};
    uint32 classes[MaxBaseDepth] = {};
    const uint32 depth = Chain(instance, modules, classes);
    for (uint32 step = 0; step < depth; ++step) {
        const BytecodeModule& module = modules[step]->Module();
        for (uint32 index = 0; index < module.rpcs.Size(); ++index) {
            const BytecodeRpc& rpc = module.rpcs[index];
            if (rpc.classIndex == classes[step] &&
                MethodOf(module.String(module.functions[rpc.function].name)) == method) {
                out.module = modules[step];
                out.index = index;
                return true;
            }
        }
    }

    return false;
}

bool VmSession::FindMethod(uint32 instance, StringView method, const VmLinkedModule*& module,
                           uint32& function) const noexcept {
    const VmLinkedModule* modules[MaxBaseDepth] = {};
    uint32 classes[MaxBaseDepth] = {};
    const uint32 depth = Chain(instance, modules, classes);
    for (uint32 step = 0; step < depth; ++step) {
        const BytecodeModule& code = modules[step]->Module();
        const StringView owner = code.String(code.classes[classes[step]].name);
        for (uint32 index = 0; index < code.functions.Size(); ++index) {
            if (IsMethod(code.String(code.functions[index].name), owner, method)) {
                module = modules[step];
                function = index;
                return true;
            }
        }
    }

    return false;
}

void VmSession::NoteRpcDrop(const Item& item, VmRpcDrop reason) noexcept {
    ++droppedRpcs_;
    NoteRpcSite(item, reason);
}

void VmSession::NoteRpcSite(const Item& item, VmRpcDrop reason) noexcept {
    const BytecodeModule& module = item.module->Module();
    VmIgnoredSite site;
    site.module = item.module;
    site.generation = item.module->generation_;
    site.function = item.callFunction;
    site.address = item.callAddress;
    site.reason = VmRpcDropReason | static_cast<uint32>(reason);
    site.instance = item.publisher;
    const usize word = usize(module.functions[item.callFunction].firstWord) + item.callAddress;
    if (word < module.locations.Size()) {
        site.location = module.locations[word];
    }

    RecordIgnored(site);
}

VmFaultKind VmSession::SendRpc(const RpcCallSite& site, Span<const uint64> scalars,
                               Span<const uint64> refs, Span<VmBuffer* const> buffers,
                               ErrorCode& error) noexcept {
    const uint64 receiver = refs.IsEmpty() ? 0 : refs[0];
    const uint32 instance = receiver == 0 ? NoBytecodeIndex : Find(receiver);
    if (instance == NoBytecodeIndex) {
        return VmFaultKind::ContractViolation;
    }

    const BytecodeModule& caller = site.module->Module();
    const BytecodeRef& ref = caller.refs[site.ref];
    Item item;
    item.publisher = receiver;
    item.module = site.module;
    item.callFunction = site.function;
    item.callAddress = site.address;
    // reload 뒤에도 도는 옛 실행이 부르면 대상은 새 클래스다. RPC가 없어졌거나 매개변수 형태가
    // 다르면 옛 실행이 만든 값을 새 본문에 줄 수 없다.
    RpcEntry entry;
    if (!FindRpc(instance, MethodOf(caller.String(ref.name)), entry) ||
        entry.module->Module().String(entry.module->Module().rpcs[entry.index].signature) !=
            caller.String(ref.detail)) {
        NoteRpcDrop(item, VmRpcDrop::SignatureChanged);
        return VmFaultKind::None;
    }

    const BytecodeModule& owner = entry.module->Module();
    const BytecodeRpc& rpc = owner.rpcs[entry.index];
    if (!TakesSlots(owner.functions[rpc.function], scalars.Size(), refs.Size(), buffers.Size())) {
        return VmFaultKind::ContractViolation;
    }

    if (host_ != nullptr && !host_->RunsRpcHere(receiver, rpc.target)) {
        NoteRpcDrop(item, VmRpcDrop::NotSent);
        return VmFaultKind::None;
    }

    const uint64 root = currentRoot_ == 0 ? nextRoot_++ : currentRoot_;
    currentRoot_ = root;
    const VmFaultKind fault =
        Enqueue(receiver, VmEventKey(), site.module, NoBytecodeIndex, currentDepth_ + 1, root,
                scalars, Span<const uint64>(refs.Data() + 1, refs.Size() - 1), buffers, error);
    if (fault == VmFaultKind::None && error == ErrorCode::None) {
        Item& queued = queue_[queue_.Size() - 1];
        queued.rpc = true;
        queued.targetModule = entry.module;
        queued.rpcEntry = entry.index;
        queued.callFunction = site.function;
        queued.callAddress = site.address;
    }

    return fault;
}

bool VmSession::RpcReceiverGone(uint64 receiver) const noexcept {
    const uint32 instance = Find(receiver);
    return instance == NoBytecodeIndex || !instances_[instance].attached ||
           instances_[instance].isolated || InstancePending(instance);
}

Result<void> VmSession::TakeQueuedRpc(const Item& item) noexcept {
    if (!RpcReceiverGone(item.publisher)) {
        // 앞서 부른 것이 기다리는 루트면 대상이 준비됐어도 뒤에 선다(SL SD82).
        uint64 root = item.publisher;
        const bool waits = host_ != nullptr && host_->RpcWaits(item.publisher, root);
        if (waits || waitingRoots_.Find(root) != nullptr) {
            return HoldRpc(item, root);
        }
    }

    return RunRpc(item, itemValues_, itemBuffers_);
}

Result<void> VmSession::HoldRpc(const Item& item, uint64 root) noexcept {
    const uint32* waiting = waitingRoots_.Find(root);
    if (waiting != nullptr && *waiting >= MaxWaitingRpcsPerRoot) {
        NoteRpcDrop(item, VmRpcDrop::TooManyWaiting);
        return Result<void>::Success();
    }

    Item held = item;
    held.waitingRoot = root;
    held.firstScalar = static_cast<uint32>(waitingValues_.Size());
    held.firstRef = held.firstScalar + held.scalarCount;
    held.firstBuffer = static_cast<uint32>(waitingBuffers_.Size());
    const auto undo = [&]() noexcept {
        static_cast<void>(waitingValues_.TryResize(held.firstScalar));
        static_cast<void>(waitingBuffers_.TryResize(held.firstBuffer));
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    };
    // Ref는 Scalar 바로 뒤에 있다(Enqueue).
    if (!waitingValues_.TryAppend(Span<const uint64>(itemValues_.Data() + item.firstScalar,
                                                     item.scalarCount + item.refCount)) ||
        !waitingBuffers_.TryAppend(
            Span<VmBuffer* const>(itemBuffers_.Data() + item.firstBuffer, item.bufferCount)) ||
        !waitingRpcs_.TryPushBack(held)) {
        return undo();
    }

    auto count = waitingRoots_.FindOrAdd(root, uint32{0});
    if (!count) {
        static_cast<void>(waitingRpcs_.TryResize(waitingRpcs_.Size() - 1));
        return undo();
    }

    ++*count.Value().value;
    ++waitingRpcCount_;
    for (uint32 at = held.firstBuffer; at < held.firstBuffer + held.bufferCount; ++at) {
        execution_.Retain(waitingBuffers_[at]);
    }

    return Result<void>::Success();
}

void VmSession::TakeWaitingRpc(Item& item) noexcept {
    uint32* count = waitingRoots_.Find(item.waitingRoot);
    if (count == nullptr) {
        platform::Fatal("Sparks waiting RPC count underflow");
    }

    if (--*count == 0) {
        static_cast<void>(waitingRoots_.Erase(item.waitingRoot));
    }

    item.publisher = 0;
    --waitingRpcCount_;
}

void VmSession::ReleaseWaitingBuffers(const Item& item) noexcept {
    for (uint32 at = item.firstBuffer; at < item.firstBuffer + item.bufferCount; ++at) {
        execution_.Release(waitingBuffers_[at]);
        waitingBuffers_[at] = nullptr;
    }
}

void VmSession::DiscardWaitingRpcs(uint64 root) noexcept {
    for (Item& item : waitingRpcs_) {
        if (item.publisher != 0 && item.root == root) {
            TakeWaitingRpc(item);
            ReleaseWaitingBuffers(item);
        }
    }

    if (!runningWaiting_) {
        CompactWaitingRpcs();
    }
}

Result<void> VmSession::ReserveWaitingRoots() noexcept {
    return waitingRoots_.Reserve(waitingRoots_.Count());
}

void VmSession::RecountWaitingRoots() noexcept {
    waitingRoots_.Clear();
    for (const Item& item : waitingRpcs_) {
        if (item.publisher == 0) {
            continue;
        }

        auto count = waitingRoots_.FindOrAdd(item.waitingRoot, uint32{0});
        if (!count) {
            platform::Fatal("Reserved Sparks waiting RPC counts could not take a remap");
        }

        ++*count.Value().value;
    }
}

void VmSession::ClearWaitingRpcs() noexcept {
    for (Item& item : waitingRpcs_) {
        if (item.publisher != 0) {
            ReleaseWaitingBuffers(item);
        }
    }

    waitingRpcs_.Clear();
    waitingValues_.Clear();
    waitingBuffers_.Clear();
    waitingRoots_.Clear();
    waitingRpcCount_ = 0;
}

void VmSession::CompactWaitingRpcs() noexcept {
    // 항목과 값의 순서가 같으므로 앞에서부터 당긴다.
    usize kept = 0;
    uint32 values = 0;
    uint32 buffers = 0;
    for (usize at = 0; at < waitingRpcs_.Size(); ++at) {
        Item item = waitingRpcs_[at];
        if (item.publisher == 0) {
            continue;
        }

        const uint32 valueCount = item.scalarCount + item.refCount;
        for (uint32 value = 0; value < valueCount; ++value) {
            waitingValues_[values + value] = waitingValues_[item.firstScalar + value];
        }

        for (uint32 buffer = 0; buffer < item.bufferCount; ++buffer) {
            waitingBuffers_[buffers + buffer] = waitingBuffers_[item.firstBuffer + buffer];
        }

        item.firstScalar = values;
        item.firstRef = values + item.scalarCount;
        item.firstBuffer = buffers;
        values += valueCount;
        buffers += item.bufferCount;
        waitingRpcs_[kept++] = item;
    }

    static_cast<void>(waitingRpcs_.TryResize(kept));
    static_cast<void>(waitingValues_.TryResize(values));
    static_cast<void>(waitingBuffers_.TryResize(buffers));
}

Result<void> VmSession::RunWaitingRpcs() noexcept {
    if (closed_ || execution_.running_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (waitingRpcs_.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto opened = BeginPhase(); !opened) {
        return opened;
    }

    // 앞 진입에서 기다린 것은 새 연쇄다. 도는 동안 뒤에 붙는 것은 자기 깊이를 지닌다.
    for (Item& item : waitingRpcs_) {
        item.depth = 1;
        item.root = nextRoot_++;
        item.carried = true;
    }

    Result<void> status = Result<void>::Success();
    blockedRoots_.Clear();
    runningWaiting_ = true;
    // 도는 동안 목록이 자랄 수 있으므로 번호로 다시 읽는다.
    for (usize at = 0; at < waitingRpcs_.Size() && deliveredInPhase_ < MaxDeliveriesPerPhase;
         ++at) {
        const Item item = waitingRpcs_[at];
        if (item.publisher == 0 || blockedRoots_.Contains(item.waitingRoot)) {
            continue;
        }

        uint64 root = item.waitingRoot;
        if (!RpcReceiverGone(item.publisher) && host_ != nullptr &&
            host_->RpcWaits(item.publisher, root)) {
            if (auto blocked = blockedRoots_.Insert(item.waitingRoot, uint8{1}); !blocked) {
                status = Result<void>::Failure(blocked.Error());
                break;
            }

            continue;
        }

        // 본문이 같은 루트로 다시 부르면 남은 것이 있을 때만 이 목록의 끝에 선다.
        TakeWaitingRpc(waitingRpcs_[at]);
        ++deliveredInPhase_;
        status = RunRpc(item, waitingValues_, waitingBuffers_);
        ReleaseWaitingBuffers(item);
        if (status) {
            status = Drain();
        }

        if (!status) {
            break;
        }
    }

    runningWaiting_ = false;
    CompactWaitingRpcs();
    if (status) {
        status = Drain();
    }

    execution_.keepLogs_ = false;
    return status;
}

Result<void> VmSession::RunRpc(const Item& item, const Array<uint64>& values,
                               const Array<VmBuffer*>& held) noexcept {
    if (RpcReceiverGone(item.publisher)) {
        NoteRpcDrop(item, VmRpcDrop::ReceiverGone);
        return Result<void>::Success();
    }

    // 부른 뒤에 reload했으면 새 본문을 돌린다. 매개변수가 바뀌었으면 앞 값의 뜻이 달라진다.
    const uint32 instance = Find(item.publisher);
    const BytecodeModule& sent = item.targetModule->Module();
    const BytecodeRpc& call = sent.rpcs[item.rpcEntry];
    RpcEntry entry;
    if (!FindRpc(instance, MethodOf(sent.String(sent.functions[call.function].name)), entry) ||
        entry.module->Module().String(entry.module->Module().rpcs[entry.index].signature) !=
            sent.String(call.signature) ||
        !TakesSlots(
            entry.module->Module().functions[entry.module->Module().rpcs[entry.index].function],
            item.scalarCount, usize(item.refCount) + 1, item.bufferCount)) {
        NoteRpcDrop(item, VmRpcDrop::SignatureChanged);
        return Result<void>::Success();
    }

    const BytecodeModule& code = entry.module->Module();
    const BytecodeRpc& rpc = code.rpcs[entry.index];
    if (IsStripped(code, rpc.function)) {
        NoteRpcDrop(item, VmRpcDrop::BodyNotInBuild);
        return Result<void>::Success();
    }

    uint64 refs[BytecodeFrameSlots] = {item.publisher};
    for (uint32 at = 0; at < item.refCount; ++at) {
        // 늦게 도는 호출의 죽은 객체는 null이다. `?` 없는 매개변수면 돌리지 않는다.
        const uint64 value = values[item.firstRef + at];
        const bool dead =
            item.carried && value != 0 && (host_ == nullptr || !host_->IsAlive(value));
        if (dead && IsRequired(rpc, at)) {
            NoteRpcDrop(item, VmRpcDrop::ArgumentGone);
            return Result<void>::Success();
        }

        refs[at + 1] = dead ? 0 : value;
    }

    const Span<const uint64> receiverFirst(refs, item.refCount + 1);
    currentDepth_ = item.depth;
    currentRoot_ = item.root;
    const uint32 outerInstance = currentInstance_;
    currentInstance_ = instance;
    Result<void> status = Result<void>::Success();
    if (host_ != nullptr) {
        host_->BeginRpc(item.publisher, rpc.target);
    }

    // 검증 함수가 발행하면 큐의 저장소가 옮겨질 수 있으므로 부를 때마다 다시 가리킨다.
    const auto run = [&](const VmLinkedModule& module, uint32 function) noexcept {
        return execution_.Call(
            module, function,
            Span<const uint64>(values.Data() + item.firstScalar, item.scalarCount), receiverFirst,
            Span<VmBuffer* const>(held.Data() + item.firstBuffer, item.bufferCount),
            FragmentLimits(false));
    };
#if !ROCKS_BUILD_RELEASE
    // 원격이면 접속이 끊길 값인지 개발 중에 알린다. 출시 빌드와 결과가 같도록 본문은 늘 돈다.
    const VmLinkedModule* checker = nullptr;
    uint32 validator = NoBytecodeIndex;
    if (rpc.validator != NoBytecodeIndex &&
        FindMethod(instance, code.String(rpc.validator), checker, validator) &&
        TakesSlots(checker->Module().functions[validator], item.scalarCount,
                   usize(item.refCount) + 1, item.bufferCount)) {
        status = NoteValidation(item, instance, run(*checker, validator));
    }
#endif
    Result<VmCallResult> called =
        status ? run(*entry.module, rpc.function) : Result<VmCallResult>::Failure(status.Error());
    if (host_ != nullptr) {
        host_->EndRpc();
    }

    currentInstance_ = outerInstance;
    SettleWaits(called);
    if (called) {
        if (called.Value().outcome == VmOutcome::Faulted) {
            NoteFault(instance, called.Value(), true);
        }

        Delivery delivery;
        delivery.subscriber = item.publisher;
        delivery.module = entry.module;
        delivery.function = rpc.function;
        delivery.result = called.Value();
        execution_.ReleaseReturned();
        status = deliveries_.TryPushBack(delivery) ? EndFragment()
                                                   : Result<void>::Failure(ErrorCode::OutOfMemory);
    } else {
        status = Result<void>::Failure(called.Error());
    }

    currentDepth_ = 0;
    currentRoot_ = 0;
    return status;
}

Result<void> VmSession::NoteValidation(const Item& item, uint32 instance,
                                       const Result<VmCallResult>& checked) noexcept {
    if (!checked) {
        return Result<void>::Failure(checked.Error());
    }

    if (checked.Value().outcome == VmOutcome::Faulted) {
        RecordFault(checked.Value().fault, instance);
    } else if (execution_.ReturnedSlots().IsEmpty() || execution_.ReturnedSlots()[0] == 0) {
        NoteRpcSite(item, VmRpcDrop::RefusedByValidate);
    }

    execution_.ReleaseReturned();
    return Result<void>::Success();
}

} // namespace rocks::sparks
