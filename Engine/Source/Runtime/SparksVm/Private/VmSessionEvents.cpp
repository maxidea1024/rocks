#include <Platform/Memory.h>
#include <SparksVm/VmSession.h>
#include "VmValues.h"

// 발행·전달의 구현이다(Docs/Design/SparksRuntime.ko.md 2.3절, LC6b): 연결 표, 발행 큐(FIFO·깊이·
// 단계 전달 상한·이월), Changed(조각의 시작 값과 끝 값 비교), handler 실행.

namespace rocks::sparks {

namespace {

constexpr uint32 VmEventScalarBank = static_cast<uint32>(BytecodeBank::Scalar);
constexpr uint32 VmEventRefBank = static_cast<uint32>(BytecodeBank::Ref);
constexpr uint32 VmEventBufBank = static_cast<uint32>(BytecodeBank::Buf);
constexpr uint32 VmEventMaxArguments = 256;

VmBuffer* VmEventChild(uint64 bits) noexcept {
    return reinterpret_cast<VmBuffer*>(static_cast<usize>(bits));
}

// 값 비교(SL 5.3절): 문자열 byte, 컨테이너·struct·Result 원소별(Buf 원소는 다시 비교), Text는 host
// 같음 hook(없으면 같은 버퍼만), 그 밖은 비트.
bool VmValuesEqual(const VmBuffer* left, const VmBuffer* right,
                   const VmExecution& execution) noexcept {
    if (left == right) {
        return true;
    }

    if (left == nullptr || right == nullptr || left->kind != right->kind ||
        left->count != right->count) {
        return false;
    }

    if (left->kind == VmBufferKind::String) {
        return VmStringOf(left) == VmStringOf(right);
    }

    // Text는 언어의 같음이 없다(`==` 대상 아님). 값 같음은 host가 정한다(ScriptRuntime 23.11절 —
    // 엔진 Text의 IsIdentical. hook이 없으면 다른 버퍼는 다른 값이다).
    if (left->kind == VmBufferKind::Text) {
        return execution.HostValuesSame(VmTextValue(left), VmTextValue(right));
    }

    if (left->keyBank != right->keyBank || left->keySlots != right->keySlots ||
        left->valueBank != right->valueBank || left->valueSlots != right->valueSlots ||
        (left->kind == VmBufferKind::Struct &&
         (left->capacity != right->capacity || left->indexCapacity != right->indexCapacity))) {
        return false;
    }

    const uint64* a = reinterpret_cast<const uint64*>(left->Bytes());
    const uint64* b = reinterpret_cast<const uint64*>(right->Bytes());
    if (left->kind == VmBufferKind::Struct || left->kind == VmBufferKind::Result) {
        // struct: 끝의 capacity slot이 Buf, Result: 값 bank가 Buf면 1번부터.
        const uint32 firstBuffer = left->kind == VmBufferKind::Struct ? left->count - left->capacity
                                   : left->valueBank == VmEventBufBank ? 1
                                                                       : left->count;
        for (uint32 slot = 0; slot < left->count; ++slot) {
            const bool buffer = slot >= firstBuffer;
            if (buffer ? !VmValuesEqual(VmEventChild(a[slot]), VmEventChild(b[slot]), execution)
                       : a[slot] != b[slot]) {
                return false;
            }
        }

        return true;
    }

    // 컨테이너: 원소마다 key slot 뒤 값 slot(Set은 key만, Array는 값만).
    const uint32 stride = uint32(left->keySlots) + left->valueSlots;
    for (uint32 element = 0; element < left->count; ++element) {
        for (uint32 slot = 0; slot < stride; ++slot) {
            const uint64 at = uint64(element) * stride + slot;
            const bool key = slot < left->keySlots;
            const bool buffer = (key ? left->keyBank : left->valueBank) == VmEventBufBank;
            if (buffer ? !VmValuesEqual(VmEventChild(a[at]), VmEventChild(b[at]), execution)
                       : a[at] != b[at]) {
                return false;
            }
        }
    }

    return true;
}

} // namespace

bool VmValuesSame(const VmBuffer* left, const VmBuffer* right,
                  const VmExecution& execution) noexcept {
    return VmValuesEqual(left, right, execution);
}

uint32 VmSession::QueuedCount() const noexcept {
    return static_cast<uint32>(queue_.Size() - queueHead_);
}

void VmSession::BeginEntry() noexcept {
    // 진입 하나의 기록(로그·전달)을 모은다. 적용 루프 안의 hook은 루프의 기록을 잇는다.
    if (nested_) {
        currentDepth_ = 0;
        currentRoot_ = 0;
        return;
    }

    // 시계가 멈춘 session은 단계를 열지 않는다. 바깥 진입 하나가 전달 예산의
    // 단계다(SetClockStopped).
    if (clockStopped_) {
        deliveredInPhase_ = 0;
    }

    execution_.logs_.Clear();
    execution_.logText_.Clear();
    execution_.droppedLogs_ = 0;
    deliveries_.Clear();
    // 루트·깊이는 진입마다 새로(LC6b 리뷰 S6 — 끊긴 진입의 루트를 다음 진입이 잇지 않게).
    currentDepth_ = 0;
    currentRoot_ = 0;
}

uint32 VmSession::Chain(uint32 instance, const VmLinkedModule* (&modules)[MaxBaseDepth],
                        uint32 (&classes)[MaxBaseDepth]) const noexcept {
    uint32 depth = 0;
    const VmLinkedModule* current = instances_[instance].module;
    uint32 currentClass = instances_[instance].classIndex;
    while (depth < MaxBaseDepth) {
        modules[depth] = current;
        classes[depth] = currentClass;
        ++depth;
        const VmLinkedModule* baseModule = nullptr;
        uint32 baseClass = NoBytecodeIndex;
        if (!BaseOf(*current, currentClass, baseModule, baseClass)) {
            break;
        }

        current = baseModule;
        currentClass = baseClass;
    }

    return depth;
}

void VmSession::ReleaseItem(Item& item) noexcept {
    for (uint32 at = item.firstBuffer; at < item.firstBuffer + item.bufferCount; ++at) {
        execution_.Release(itemBuffers_[at]);
        itemBuffers_[at] = nullptr;
    }

    item.bufferCount = 0;
}

VmFaultKind VmSession::Enqueue(uint64 publisher, const VmEventKey& key,
                               const VmLinkedModule* module, uint32 eventRef, uint32 depth,
                               uint64 root, Span<const uint64> scalars, Span<const uint64> refs,
                               Span<VmBuffer* const> buffers, ErrorCode& error,
                               bool native) noexcept {
    if (depth > MaxCascadeDepth) {
        // 같은 루트의 미전달 항목을 폐기한다(SL 5.4절).
        for (usize at = queueHead_; at < queue_.Size(); ++at) {
            if (queue_[at].root == root) {
                droppedElementEvents_ +=
                    queue_[at].publisher != 0 &&
                            (queue_[at].element != BytecodeElementEvent::None || queue_[at].reset)
                        ? 1
                        : 0;
                DiscardQueued(queue_[at]); // 전달하지 않는다
            }
        }

        DiscardWaitingRpcs(root);

        return VmFaultKind::CascadeLimit;
    }

    // 스크립트 큐 상한은 스크립트 항목만 센다(native 항목은 inbox 상한 — d1-D5).
    if (!native && QueuedCount() - nativeQueued_ + WaitingRpcCount() >= MaxQueuedItems) {
        return VmFaultKind::BudgetExceeded;
    }

    Item item;
    item.native = native;
    item.publisher = publisher;
    item.key = key;
    item.module = module;
    item.eventRef = eventRef;
    item.depth = depth;
    item.root = root;
    item.sequence = ++itemSequence_;
    item.firstScalar = static_cast<uint32>(itemValues_.Size());
    item.scalarCount = static_cast<uint32>(scalars.Size());
    item.firstRef = item.firstScalar + item.scalarCount;
    item.refCount = static_cast<uint32>(refs.Size());
    item.firstBuffer = static_cast<uint32>(itemBuffers_.Size());
    item.bufferCount = static_cast<uint32>(buffers.Size());
    if (!itemValues_.TryAppend(scalars) || !itemValues_.TryAppend(refs) ||
        !itemBuffers_.TryAppend(buffers) || !queue_.TryPushBack(item)) {
        error = ErrorCode::OutOfMemory;
        static_cast<void>(itemValues_.TryResize(item.firstScalar));
        static_cast<void>(itemBuffers_.TryResize(item.firstBuffer));
        return VmFaultKind::None;
    }

    for (VmBuffer* buffer : buffers) {
        execution_.Retain(buffer); // 항목이 참조를 가진다
    }

    nativeQueued_ += native ? 1 : 0;
    return VmFaultKind::None;
}

bool VmSession::AddNativePending(uint64 publisher) noexcept {
    auto slot = nativePending_.FindOrAdd(publisher, uint32{0});
    if (!slot) {
        return false;
    }

    ++*slot.Value().value;
    return true;
}

void VmSession::DropNativePending(uint64 publisher) noexcept {
    uint32* count = nativePending_.Find(publisher);
    if (count == nullptr) {
        platform::Fatal("Sparks native pending count underflow");
    }

    if (--*count == 0) {
        static_cast<void>(nativePending_.Erase(publisher));
    }
}

void VmSession::DiscardQueued(Item& item) noexcept {
    ReleaseItem(item);
    if (item.native && item.publisher != 0) {
        DropNativePending(item.publisher);
    }

    item.publisher = 0;
}

bool VmSession::AddListener(uint64 publisher) noexcept {
    auto slot = listeners_.FindOrAdd(publisher, uint32{0});
    if (!slot) {
        return false;
    }

    ++*slot.Value().value;
    return true;
}

void VmSession::DropListener(uint64 publisher) noexcept {
    uint32* count = listeners_.Find(publisher);
    if (count == nullptr) {
        if (listenersExact_) {
            platform::Fatal("Sparks listener count underflow");
        }

        return; // 색인을 버린 뒤다(HasListeners가 늘 참)
    }

    if (--*count == 0) {
        static_cast<void>(listeners_.Erase(publisher));
    }
}

void VmSession::RecountListeners() noexcept {
    listeners_.Clear();
    listenersExact_ = true;
    bool counted = true;
    for (const Connection& connection : connections_) {
        counted = counted && AddListener(connection.publisher);
    }

    for (const Wait& wait : waits_) {
        counted = counted && (!wait.listening || AddListener(wait.publisher));
    }

    if (!counted) {
        // 할당 실패: 색인을 버린다 — HasListeners가 늘 참이라 host가 거르지 않을 뿐이다.
        listeners_.Clear();
        listenersExact_ = false;
    }
}

void VmSession::NoteConnectionRemoved(const Connection& connection) noexcept {
    DropListener(connection.publisher);
    if (connection.binding == 0 || host_ == nullptr) {
        return;
    }

    if (deferEventRemovals_) {
        // reload: 확정 때 알린다(용량은 reload가 미리 확보했다 — d1-D3).
        if (!deferredRemovals_.TryPushBack(
                {connection.publisher, connection.subscriberHandle, connection.binding})) {
            platform::Fatal("Sparks reload deferred event notice push failed");
        }

        return;
    }

    host_->OnEventDisconnected(connection.publisher, connection.subscriberHandle,
                               connection.binding);
}

VmFaultKind VmSession::EnqueueFromScript(const VmLinkedModule& module, uint32 eventRef,
                                         Span<const uint64> scalars, Span<const uint64> refs,
                                         Span<VmBuffer* const> buffers, ErrorCode& error) noexcept {
    // Ref 0번이 발행자, 그 뒤가 인자다. 깊이는 지금 조각의 깊이 + 1.
    if (refs.IsEmpty() || refs[0] == 0) {
        return VmFaultKind::ContractViolation;
    }

    const uint64 root = currentRoot_ == 0 ? nextRoot_++ : currentRoot_;
    if (currentRoot_ == 0) {
        currentRoot_ = root;
    }

    return Enqueue(refs[0], module.keys_[eventRef], &module, eventRef, currentDepth_ + 1, root,
                   scalars, Span<const uint64>(refs.Data() + 1, refs.Size() - 1), buffers, error);
}

VmFaultKind VmSession::NoteWrite(uint32 instance, const VmLinkedModule& module, uint32 fieldRef,
                                 uint32 bank, uint32 at, uint32 slots, ErrorCode& error) noexcept {
    return RecordWrite(instance, &module, module.keys_[fieldRef], bank, at, slots, error);
}

Result<void> VmSession::NoteExternalWrite(uint32 instance, const VmEventKey& key, uint32 bank,
                                          uint32 at, uint32 slots) noexcept {
    if (closed_ || instance >= instances_.Size() || !instances_[instance].attached) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Instance& entry = instances_[instance];
    const usize size = bank == VmEventScalarBank ? entry.scalars.Size()
                       : bank == VmEventRefBank  ? entry.refs.Size()
                       : bank == VmEventBufBank  ? entry.buffers.Size()
                                                 : 0;
    const uint32 count = bank == VmEventBufBank ? 1 : slots;
    if (count == 0 || at > size || count > size - at) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 실행 밖이면 새 루트다(RecordWrite가 지금 루트를 쓰므로 판정 구간 밖에 두지 않는다).
    const uint64 outerRoot = currentRoot_;
    ErrorCode error = ErrorCode::None;
    const VmFaultKind fault = RecordWrite(instance, nullptr, key, bank, at, count, error);
    if (!execution_.running_) {
        currentRoot_ = outerRoot;
    }

    if (error != ErrorCode::None) {
        return Result<void>::Failure(error);
    }

    // 엔진발 쓰기의 상한 fault는 낼 명령이 없다: Changed만 버리고 센다(e2-D3).
    droppedNativeEvents_ += fault != VmFaultKind::None ? 1 : 0;
    return Result<void>::Success();
}

bool VmSession::HasStartValue(uint32 instance, uint32 bank, uint32 at) const noexcept {
    // 앞 기록이 Changed를 낼 수 없는 문맥(중첩 Disable 등)의 쓰기였으면 지금 값을 시작 값으로 새로
    // 남긴다.
    const bool publishes = !suppressWrites_ && instances_[instance].enabled;
    for (const Write& write : writes_) {
        if (write.instance == instance && write.bank == bank && write.at == at &&
            (write.reserved || !publishes)) {
            return true;
        }
    }

    return false;
}

VmFaultKind VmSession::RecordWrite(uint32 instance, const VmLinkedModule* module,
                                   const VmEventKey& key, uint32 bank, uint32 at, uint32 slots,
                                   ErrorCode& error) noexcept {
    // 활성 instance의 필드만 Changed를 낸다(초기화·Awake·Enable 중이면 아직 활성이 아니다).
    const bool publishes = !suppressWrites_ && instances_[instance].enabled;
    // 조각에서 처음 쓴 것만 남긴다(시작 값).
    if (HasStartValue(instance, bank, at)) {
        return VmFaultKind::None;
    }

    Write write;
    VmFaultKind fault = VmFaultKind::None;
    // Changed 자리를 첫 쓰기에서 확보한다(SL 5.3절 — 순서는 첫 쓰기 시점, 큐 상한·연쇄 상한은 이
    // 쓰기의 fault).
    // 상한 fault여도 시작 값은 기록한다(원천 다시 연결은 상한과 상관없다 — 18절 e2-D3; SETF는
    // fault로 조각이 끝나고 기록은 그 끝에서 판정된다).
    if (publishes) {
        const uint64 root = currentRoot_ == 0 ? nextRoot_++ : currentRoot_;
        currentRoot_ = root;
        // key 글자의 모듈을 항목이 붙든다. 이월된 항목은 그 모듈의 reload 뒤에도 전달된다.
        fault = Enqueue(instances_[instance].handle, key, module, NoBytecodeIndex,
                        currentDepth_ + 1, root, Span<const uint64>(), Span<const uint64>(),
                        Span<VmBuffer* const>(), error);
        if (error != ErrorCode::None) {
            return fault;
        }

        write.reserved = fault == VmFaultKind::None;
        write.item = write.reserved ? queue_.Size() - 1 : 0;
    }

    // 자리를 확보했으면 시작 값 기록 실패는 할당 오류다(자리를 취소한다).
    auto unreserve = [&]() noexcept -> VmFaultKind {
        if (write.reserved) {
            queue_[write.item].publisher = 0;
        }

        error = ErrorCode::OutOfMemory;
        return VmFaultKind::None;
    };
    Instance& entry = instances_[instance];
    write.instance = instance;
    write.key = key;
    write.module = module;
    write.elements = bank == VmEventBufBank && IsNetContainer(instance, at);
    if (write.elements && !publishes) {
        NoteMissedElements(instance, key);
    }

    write.bank = bank;
    write.at = at;
    write.slots = slots;
    if (bank == VmEventBufBank) {
        write.firstValue = static_cast<uint32>(writeBuffers_.Size());
        VmBuffer* start = entry.buffers[at];
        if (!writeBuffers_.TryPushBack(start)) {
            return unreserve();
        }

        execution_.Retain(start);
    } else {
        write.firstValue = static_cast<uint32>(writeValues_.Size());
        const Array<uint64>& values = bank == VmEventScalarBank ? entry.scalars : entry.refs;
        if (!writeValues_.TryAppend(Span<const uint64>(values.Data() + at, slots))) {
            return unreserve();
        }
    }

    if (!writes_.TryPushBack(write)) {
        if (bank == VmEventBufBank) {
            execution_.Release(writeBuffers_[write.firstValue]);
            static_cast<void>(writeBuffers_.TryResize(write.firstValue));
        }

        return unreserve();
    }

    return fault;
}

void VmSession::DropWrites(uint32 instance) noexcept {
    usize kept = 0;
    for (usize index = 0; index < writes_.Size(); ++index) {
        const Write write = writes_[index];
        if (write.instance != instance) {
            writes_[kept++] = write;
            continue;
        }

        if (write.bank == VmEventBufBank) {
            execution_.Release(writeBuffers_[write.firstValue]);
            writeBuffers_[write.firstValue] = nullptr;
        }

        if (write.reserved && write.item < queue_.Size()) {
            queue_[write.item].publisher = 0;
        }
    }

    static_cast<void>(writes_.TryResize(kept));
    DropBaselines(instance);
}

void VmSession::DropUnpublishedWrites(uint32 instance) noexcept {
    usize kept = 0;
    for (usize index = 0; index < writes_.Size(); ++index) {
        const Write write = writes_[index];
        if (write.instance != instance || write.reserved) {
            writes_[kept++] = write;
            continue;
        }

        if (write.bank == VmEventBufBank) {
            execution_.Release(writeBuffers_[write.firstValue]);
            writeBuffers_[write.firstValue] = nullptr;
        }
    }

    static_cast<void>(writes_.TryResize(kept));
}

bool VmSession::IsChangedSlot(usize index) const noexcept {
    for (const Write& write : writes_) {
        if (write.reserved && write.item == index) {
            return true;
        }
    }

    return false;
}

Result<void> VmSession::Reconnect(uint32 instance, const VmEventKey& field, uint8 phases) noexcept {
    // 쓴 필드를 경로 첫 마디로 쓰는 handler(instance 클래스 사슬 — 다른 모듈 기반 포함, key로
    // 대조: LC6b 리뷰 S4)의 연결을 다시 푼다. `on A.B.Changed`와 `on A.B.Reset`은 다시 연결한 뒤 한
    // 번 전달한다(SL 5.3절 — A가 null이 된 경우 포함, LC6b 리뷰 S3).
    const VmLinkedModule* chainModules[MaxBaseDepth] = {};
    uint32 chainClasses[MaxBaseDepth] = {};
    const uint32 depth = Chain(instance, chainModules, chainClasses);
    for (uint32 at = depth; at > 0; --at) {
        const VmLinkedModule& module = *chainModules[at - 1];
        const BytecodeModule& bytecode = module.Module();
        const BytecodeClass& entry = bytecode.classes[chainClasses[at - 1]];
        for (uint32 index = entry.firstHandler; index < entry.firstHandler + entry.handlerCount;
             ++index) {
            const BytecodeHandler& handler = bytecode.handlers[index];
            if (handler.pathCount == 0) {
                continue;
            }

            const uint32 ref = bytecode.handlerPaths[handler.firstPath];
            if (bytecode.refs[ref].kind != BytecodeRefKind::Field ||
                !(module.keys_[ref] == field)) {
                continue;
            }

            if (auto connected = Connect(instance, &module, index, phases); !connected) {
                return connected;
            }

            // 원소 이벤트는 다시 읽으라는 Reset만 낸다(ScriptRuntime 56장 7b-D32).
            const bool whole =
                WatchesField(bytecode, handler) && (handler.element == BytecodeElementEvent::None ||
                                                    handler.element == BytecodeElementEvent::Reset);
            if ((phases & ConnectAdd) == 0 || !whole || handler.pathCount < 2) {
                continue;
            }

            if (auto queued = QueueForHandler(instance, module, index, module.keys_[ref]);
                !queued) {
                return queued;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> VmSession::QueueForHandler(uint32 instance, const VmLinkedModule& module,
                                        uint32 handler, const VmEventKey& key) noexcept {
    ErrorCode error = ErrorCode::None;
    const uint64 root = currentRoot_ == 0 ? nextRoot_++ : currentRoot_;
    const VmFaultKind fault =
        Enqueue(instances_[instance].handle, key, &module, NoBytecodeIndex, currentDepth_ + 1, root,
                Span<const uint64>(), Span<const uint64>(), Span<VmBuffer* const>(), error);
    if (error != ErrorCode::None) {
        return Result<void>::Failure(error);
    }

    if (fault != VmFaultKind::None) {
        const bool element =
            module.Module().handlers[handler].element != BytecodeElementEvent::None;
        droppedElementEvents_ += element ? 1 : 0;
        return Result<void>::Success();
    }

    Item& item = queue_[queue_.Size() - 1];
    item.target = instance;
    item.targetSerial = instances_[instance].serial;
    item.targetModule = &module;
    item.targetHandler = handler;
    return Result<void>::Success();
}

Result<void> VmSession::EndFragment() noexcept {
    // host가 조각 동안 바뀐 엔진 값을 판정해 넣는다(18절 e1b — 그 안의 PostNative는 실행 중 길).
    if (host_ != nullptr && !closed_ && !fragmentHook_) {
        fragmentHook_ = true;
        host_->OnFragmentEnded(suppressChanged_);
        fragmentHook_ = false;
    }

    // Changed: 시작 값과 끝 값이 다르면 항목을 넣는다(억제 문맥이 아니면). 원천 필드가 바뀐 연결은
    // 다시 푼다.
    Result<void> status = Result<void>::Success();
    for (usize index = 0; index < writes_.Size(); ++index) {
        const Write write = writes_[index];
        if (write.instance >= instances_.Size() || !instances_[write.instance].attached) {
            if (write.bank == VmEventBufBank) {
                execution_.Release(writeBuffers_[write.firstValue]);
            }

            continue;
        }

        Instance& entry = instances_[write.instance];
        bool same = true;
        bool resetOnly = false;
        if (write.bank == VmEventBufBank) {
            VmBuffer* start = writeBuffers_[write.firstValue];
            const VmBuffer* end = entry.buffers[write.at];
            same = write.elements ? VmNetValuesSame(start, end, execution_, *allocator_)
                                  : VmValuesEqual(start, end, execution_);
            if (write.elements && write.reserved && !QueueElementEvents(write, start, end, same)) {
                // 원소 이벤트를 내지 못했다: 첫 쓰기가 잡아 둔 자리로 Reset을 낸다. 필드 전체는
                // 그대로고 조각 도중에 켜진 연결만 달라졌으면 Changed 없이 Reset만 낸다.
                ++droppedElementEvents_;
                Item& slot = queue_[write.item];
                resetOnly = same;
                slot.element = same ? BytecodeElementEvent::Reset : BytecodeElementEvent::None;
                slot.reset = !same;
            }

            execution_.Release(start);
        } else {
            const Array<uint64>& values =
                write.bank == VmEventScalarBank ? entry.scalars : entry.refs;
            for (uint32 slot = 0; slot < write.slots && same; ++slot) {
                same = values[write.at + slot] == writeValues_[write.firstValue + slot];
            }
        }

        // Changed 자리(첫 쓰기에서 확보 — SL 5.3절): 값이 같으면 취소한다. key는 필드 key이고 전달
        // 대조는 eventRef NoIndex로 Changed를 가린다.
        if (same && !resetOnly && write.reserved && write.item < queue_.Size()) {
            queue_[write.item].publisher = 0;
        }

        writes_[index].changed = !same;
    }

    DropBaselines(NoBytecodeIndex);

    // 경로 원천 필드가 바뀌었으면 활성 instance의 그 handler 연결을 다시 푼다(SL 5.5절 — 그 필드를
    // 경로 첫 마디로 쓰는 handler, 원천이 처음 채워진 경우 포함). 바뀐 모든 필드의 낡은 연결을 먼저
    // 지우고 그다음 더한다(LC6d4 리뷰 B2).
    const uint8 phases[] = {ConnectRemove, ConnectAdd};
    for (const uint8 phase : phases) {
        for (usize index = 0; index < writes_.Size() && status; ++index) {
            const Write& write = writes_[index];
            // 같은 필드의 기록이 둘이면(RecordWrite) 한 번만 다시 푼다.
            bool repeated = false;
            for (usize at = 0; at < index && !repeated; ++at) {
                repeated = writes_[at].changed && writes_[at].instance == write.instance &&
                           writes_[at].bank == write.bank && writes_[at].at == write.at;
            }

            if (write.changed && !repeated && write.instance < instances_.Size() &&
                instances_[write.instance].attached && instances_[write.instance].enabled) {
                status = Reconnect(write.instance, write.key, phase);
            }
        }
    }

    writes_.Clear();
    writeValues_.Clear();
    writeBuffers_.Clear();
    if (status && missedElements_ && !suppressWrites_) {
        status = SendMissedResets();
    }

    return status;
}

Result<void> VmSession::ResolvePath(uint32 instance, const VmLinkedModule& module, uint32 firstPath,
                                    uint32 pathCount, Array<uint64>& publishers,
                                    bool& fromArray) noexcept {
    publishers.Clear();
    fromArray = false;
    if (!publishers.TryPushBack(instances_[instance].handle)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Array<uint64> next(*allocator_);
    for (uint32 step = firstPath; step < firstPath + pathCount; ++step) {
        const uint32 ref = module.Module().handlerPaths[step];
        const BytecodeRef& entry = module.Module().refs[ref];
        next.Clear();
        fromArray = false;
        if (entry.kind == BytecodeRefKind::Context) {
            // 문맥 객체(host).
            if (host_ == nullptr) {
                publishers.Clear();
                return Result<void>::Success();
            }

            uint64 handle = 0;
            VmHostCall call;
            call.execution_ = &execution_;
            call.binding_ = module.hosts_[ref].id;
            call.refs_ = Span<uint64>(&handle, 1);
            if (host_->GetContext(call) != VmFaultKind::None || call.error_ != ErrorCode::None) {
                publishers.Clear();
                return call.error_ == ErrorCode::None ? Result<void>::Success()
                                                      : Result<void>::Failure(call.error_);
            }

            if (!next.TryPushBack(handle)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        } else {
            for (const uint64 object : publishers) {
                if (object == 0 || host_ == nullptr || !host_->IsAlive(object)) {
                    continue;
                }

                // 로컬 필드는 instance 저장소, 엔진 필드는 host.
                const VmLinkedModule::LocalField& local = module.localFields_[ref];
                uint64 value = 0;
                VmBuffer* container = nullptr;
                if (local.classIndex != NoBytecodeIndex) {
                    uint64* values = nullptr;
                    VmBuffer** buffers = nullptr;
                    uint32 owner = NoBytecodeIndex;
                    uint32 where = 0;
                    // 다른 모듈 필드는 주인 링크의 클래스다(EI6e4 e4-D4). 대상을 다시 링크했으면
                    // 읽지 않고 그 publisher는 Changed 원천에서 조용히 빠진다(FieldSlots 실패와
                    // 같다 — 다시 LinkImports하면 다음 연결에서 돌아온다).
                    const VmLinkedModule* fieldModule = module.FieldOwner(ref);
                    if (fieldModule == nullptr ||
                        !FieldSlots(object, *fieldModule, local.classIndex, local.bank,
                                    local.offset, local.slots, values, buffers, owner, where)) {
                        continue;
                    }

                    value = local.bank == VmEventRefBank ? values[0] : 0;
                    container = local.bank == VmEventBufBank ? buffers[0] : nullptr;
                } else if (module.hosts_[ref].bank == VmEventRefBank) {
                    VmHostCall call;
                    call.execution_ = &execution_;
                    call.binding_ = module.hosts_[ref].id;
                    call.refs_ = Span<uint64>(&value, 1);
                    if (host_->GetField(call, object) != VmFaultKind::None ||
                        call.error_ != ErrorCode::None) {
                        value = 0;
                    }
                }

                if (container != nullptr && VmIsList(container->kind) &&
                    container->valueBank == VmEventRefBank && container->valueSlots == 1) {
                    // 배열 원천: 원소마다(같은 객체는 하나 — SL 5.5절).
                    fromArray = true;
                    for (uint32 element = 0; element < container->count; ++element) {
                        const uint64 source =
                            VmContainerElement(container, element)[container->keySlots];
                        bool seen = false;
                        for (const uint64 known : next) {
                            seen = seen || known == source;
                        }

                        if (!seen && source != 0 && !next.TryPushBack(source)) {
                            return Result<void>::Failure(ErrorCode::OutOfMemory);
                        }
                    }
                } else if (value != 0 && !next.TryPushBack(value)) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }
        }

        publishers.Clear();
        if (!publishers.TryAppend(next.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

Result<void> VmSession::Connect(uint32 instance, const VmLinkedModule* only, uint32 onlyHandler,
                                uint8 phases) noexcept {
    // instance의 클래스 사슬(기반 먼저)의 handler마다 경로를 풀어 연결을 맞춘다: 남는 발행자의
    // 항목은 순번을 지키고, 사라진 것은 지우고, 새것은 끝에 더한다.
    const VmLinkedModule* chainModules[MaxBaseDepth] = {};
    uint32 chainClasses[MaxBaseDepth] = {};
    const uint32 depth = Chain(instance, chainModules, chainClasses);
    Array<uint64> publishers(*allocator_);
    for (uint32 at = depth; at > 0; --at) {
        const VmLinkedModule& module = *chainModules[at - 1];
        const BytecodeModule& bytecode = module.Module();
        const BytecodeClass& entry = bytecode.classes[chainClasses[at - 1]];
        for (uint32 index = entry.firstHandler; index < entry.firstHandler + entry.handlerCount;
             ++index) {
            if ((only != nullptr && (&module != only || index != onlyHandler))) {
                continue;
            }

            const BytecodeHandler& handler = bytecode.handlers[index];
            const bool changed = WatchesField(bytecode, handler);
            if (handler.eventRef == NoBytecodeIndex && !changed) {
                continue; // 풀지 못한 경로(widget 등 — 연동 단계)
            }

            // Changed·원소 이벤트는 마지막 마디가 감시 필드: 발행자는 그 앞까지.
            const uint32 sourceCount = changed ? handler.pathCount - 1 : handler.pathCount;
            bool fromArray = false;
            if (auto resolved = ResolvePath(instance, module, handler.firstPath, sourceCount,
                                            publishers, fromArray);
                !resolved) {
                return resolved;
            }

            const VmEventKey key =
                changed ? module.keys_[bytecode.handlerPaths[handler.firstPath + sourceCount]]
                        : module.keys_[handler.eventRef];
            // 사라진 발행자의 항목을 지운다.
            if ((phases & ConnectRemove) == 0) {
                goto add;
            }

            {
                usize kept = 0;
                for (usize at2 = 0; at2 < connections_.Size(); ++at2) {
                    Connection& connection = connections_[at2];
                    bool remove = false;
                    if (connection.subscriber == instance && connection.module == &module &&
                        connection.handler == index) {
                        remove = true;
                        for (const uint64 publisher : publishers) {
                            remove = remove && publisher != connection.publisher;
                        }
                    }

                    if (remove) {
                        NoteConnectionRemoved(connection);
                    } else {
                        connections_[kept++] = connection;
                    }
                }

                static_cast<void>(connections_.TryResize(kept));
            }

        add:
            if ((phases & ConnectAdd) == 0) {
                continue;
            }

            // 새 발행자를 끝에 더한다(이 instance의 연결 수는 한 번 세고 더할 때마다 올린다).
            // host가 묶은 엔진 Event면 더할 때 host에 알린다(d1-D3). 감시 엔진 필드의 Changed는
            // host Changed 원천이다(Sparks 필드는 0 — 18절 e1-D3).
            const uint64 binding =
                changed
                    ? module.hosts_[bytecode.handlerPaths[handler.firstPath + sourceCount]].changes
                    : module.hosts_[handler.eventRef].id;
            uint32 mine = 0;
            for (const Connection& other : connections_) {
                mine += other.subscriber == instance ? 1 : 0;
            }

            for (const uint64 publisher : publishers) {
                bool exists = false;
                for (const Connection& connection : connections_) {
                    exists = exists ||
                             (connection.subscriber == instance && connection.module == &module &&
                              connection.handler == index && connection.publisher == publisher);
                }

                // 격리된 instance는 Sparks 이벤트의 발행자로 다시 연결하지 않는다(사용자 코드를
                // 돌리지 않는다 — LC6d3 리뷰 위험). 엔진 Event는 C++가 계속 발행한다(d1-D3).
                const uint32 owner = Find(publisher);
                if (exists ||
                    (binding == 0 && owner != NoBytecodeIndex && instances_[owner].isolated)) {
                    continue;
                }

                // 구독 연결 상한: 만들지 않고 센다(연결은 조각 밖에서 생긴다 — fault 아님).
                if (mine >= budgets_.connectionsPerInstance ||
                    connections_.Size() >= budgets_.connectionsPerSession) {
                    ++droppedConnections_;
                    continue;
                }

                Connection connection;
                connection.publisher = publisher;
                connection.key = key;
                connection.subscriber = instance;
                connection.module = &module;
                connection.handler = index;
                connection.fromArray = fromArray;
                connection.binding = binding;
                connection.changed = changed;
                connection.element = handler.element;
                connection.activeSince = itemSequence_;
                connection.subscriberHandle = instances_[instance].handle;
                // 용량을 먼저 확보하고 통지가 성공한 뒤 넣는다(통지 짝 — d1-D3).
                if (!connections_.TryEnsureCapacity(connections_.Size() + 1) ||
                    !AddListener(publisher)) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                if (binding != 0 && host_ != nullptr) {
                    if (deferEventRemovals_ &&
                        !reloadAdds_.TryEnsureCapacity(reloadAdds_.Size() + 1)) {
                        DropListener(publisher);
                        return Result<void>::Failure(ErrorCode::OutOfMemory);
                    }

                    if (auto noticed = host_->OnEventConnected(
                            publisher, connection.subscriberHandle, binding, key);
                        !noticed) {
                        DropListener(publisher);
                        return noticed;
                    }

                    if (deferEventRemovals_ &&
                        !reloadAdds_.TryPushBack(
                            {publisher, connection.subscriberHandle, binding})) {
                        platform::Fatal("Sparks reload event notice push failed");
                    }
                }

                connection.order = nextOrder_++;
                if (!connections_.TryPushBack(connection)) {
                    platform::Fatal("Sparks reserved connection push failed");
                }

                ++mine;
            }
        }
    }

    return Result<void>::Success();
}

void VmSession::Disconnect(uint32 instance) noexcept {
    // 구독자가 instance이거나 발행자가 그 handle인 항목을 지운다(SL 5.5절). 다른 구독자의 엔진
    // Event 연결은 남긴다(격리 — C++가 계속 발행한다, 파괴 — host 수리가 이월 항목 뒤에 지운다,
    // d1-D3).
    const uint64 handle = instances_[instance].handle;
    usize kept = 0;
    for (usize at = 0; at < connections_.Size(); ++at) {
        const Connection connection = connections_[at];
        // host Changed 연결은 발행자와 함께 지운다(인자 없는 Changed의 늦은 전달은 뜻이 없다 —
        // 18절 e1-D3).
        const bool keepPublished = connection.binding != 0 && !connection.changed;
        if (connection.subscriber != instance &&
            (connection.publisher != handle || keepPublished)) {
            connections_[kept++] = connection;
        } else {
            NoteConnectionRemoved(connection);
        }
    }

    static_cast<void>(connections_.TryResize(kept));
}

Result<void> VmSession::DisconnectPublisher(uint64 publisher, uint64 binding) noexcept {
    if (execution_.running_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize kept = 0;
    for (usize at = 0; at < connections_.Size(); ++at) {
        const Connection connection = connections_[at];
        if (binding != 0 && connection.publisher == publisher && connection.binding == binding) {
            NoteConnectionRemoved(connection);
        } else {
            connections_[kept++] = connection;
        }
    }

    static_cast<void>(connections_.TryResize(kept));
    // 그 발행자·묶음의 끝나지 않은 대기는 실패한다(발행자 파괴 — d1b1). FailWait가 실행을 취소하며
    // 대기를 돌려받아도 표 크기는 그대로다(번호로 다시 읽는다).
    for (uint32 index = 0; binding != 0 && index < waits_.Size(); ++index) {
        const Wait& wait = waits_[index];
        if (wait.used && wait.kind == WaitKind::Event && wait.publisher == publisher &&
            wait.binding == binding && !wait.done && !wait.cancelled) {
            FailWait(index);
            // 정지 실행이 아직 없거나(기다리기 전) 부모가 이미 끝난 대기는 FailWait가 그대로 둔다:
            // 더 받지 않게 취소 표시하고 구독을 놓는다(host 칸이 0이 되게 — d1b1 리뷰). 전제:
            // 언어는 대기 handle을 만든 조각 안에서 바로 기다리거나 묶는다(일급 대기 값이 생기면
            // 다시 본다).
            Wait& left = waits_[index];
            if (left.used && left.kind == WaitKind::Event && left.publisher == publisher &&
                left.binding == binding && !left.done && !left.cancelled) {
                left.cancelled = true;
                EndWaitNotice(left);
            }
        }
    }

    return Result<void>::Success();
}

Result<void> VmSession::Drain() noexcept {
    // FIFO: 항목 하나를 꺼내 그때 활성인 연결을 순번대로 실행한 뒤 다음 항목(SL 5.4절).
    if (auto ended = EndFragment(); !ended) {
        return ended;
    }

    while (queueHead_ < queue_.Size()) {
        if (deliveredInPhase_ >= MaxDeliveriesPerPhase) {
            for (usize at = queueHead_; at < queue_.Size(); ++at) {
                queue_[at].carried = true; // 다음 단계로 이월
            }

            break;
        }

        Item item = queue_[queueHead_++];
        nativeQueued_ -= item.native ? 1 : 0;
        if (item.publisher == 0) {
            continue; // 폐기된 항목(연쇄 상한)
        }

        if (item.native) {
            DropNativePending(item.publisher); // 전달을 시작한 항목은 더 이월되지 않는다
        }

        ++deliveredInPhase_;
        if (item.rpc) {
            auto taken = TakeQueuedRpc(item);
            ReleaseItem(item);
            if (!taken) {
                return taken;
            }

            continue;
        }

        // 구독자 하나 항목(c3-D2)은 그 instance가 그대로일 때만 전달한다.
        const bool onlyGone = item.only != NoBytecodeIndex &&
                              (item.only >= instances_.Size() || !instances_[item.only].attached ||
                               instances_[item.only].serial != item.onlySerial);
        // 연결 표를 순번대로(전달 중 바뀔 수 있으므로 번호로 다시 읽는다).
        uint64 lastOrder = 0;
        bool targetDone = false;
        for (;;) {
            Connection connection;
            if (onlyGone) {
                break;
            }

            if (item.target != NoBytecodeIndex) {
                // 한 handler에만(경로 원천 — SL 5.3절): 그 instance가 그대로 활성일 때 한 번.
                if (targetDone || item.target >= instances_.Size() ||
                    !instances_[item.target].attached || !instances_[item.target].enabled ||
                    InstancePending(item.target) ||
                    instances_[item.target].serial != item.targetSerial) {
                    break;
                }

                targetDone = true;
                connection.subscriber = item.target;
                connection.module = item.targetModule;
                connection.handler = item.targetHandler;
            } else {
                usize chosen = connections_.Size();
                for (usize at = 0; at < connections_.Size(); ++at) {
                    const Connection& connection = connections_[at];
                    if (connection.active && connection.order > lastOrder &&
                        connection.publisher == item.publisher && Receives(connection, item) &&
                        connection.key == item.key &&
                        (item.only == NoBytecodeIndex || connection.subscriber == item.only) &&
                        (chosen == connections_.Size() ||
                         connection.order < connections_[chosen].order)) {
                        chosen = at;
                    }
                }

                // 이벤트 대기(SparksRuntime 2.5절): 연결과 같은 순번 공간에서 등록 순으로, 등록
                // 뒤에 넣은 항목만 받는다.
                uint32 waitChosen = NoBytecodeIndex;
                for (uint32 at = 0; at < waits_.Size(); ++at) {
                    const Wait& wait = waits_[at];
                    // 대기 주인이 파괴 대기면 받지 않는다(host 판정은 일치한 대기에만 묻는다 —
                    // b2-D7).
                    if (wait.used && wait.kind == WaitKind::Event && !wait.done &&
                        !wait.cancelled && item.element == BytecodeElementEvent::None &&
                        wait.publisher == item.publisher && wait.key == item.key &&
                        wait.afterSequence < item.sequence &&
                        (item.only == NoBytecodeIndex || wait.instance == item.only) &&
                        !(wait.instance < instances_.Size() && InstancePending(wait.instance)) &&
                        wait.connectionOrder > lastOrder &&
                        (chosen == connections_.Size() ||
                         wait.connectionOrder < connections_[chosen].order) &&
                        (waitChosen == NoBytecodeIndex ||
                         wait.connectionOrder < waits_[waitChosen].connectionOrder)) {
                        waitChosen = at;
                    }
                }

                if (waitChosen != NoBytecodeIndex) {
                    lastOrder = waits_[waitChosen].connectionOrder;
                    CompleteWait(waitChosen);
                    const uint32 top = WaitRoot(waitChosen);
                    const uint32 owner = waits_[top].suspension;
                    if (waits_[top].done && owner != NoBytecodeIndex && owner < suspended_.Size() &&
                        suspended_[owner].live) {
                        if (auto resumed = ResumeSuspended(owner, suspended_[owner].wait,
                                                           item.depth, item.root, true);
                            !resumed) {
                            ReleaseItem(item);
                            return resumed;
                        }
                    }

                    continue;
                }

                if (chosen == connections_.Size()) {
                    break;
                }

                connection = connections_[chosen];
                lastOrder = connection.order;
                if (InstancePending(connection.subscriber) ||
                    instances_[connection.subscriber].isolated) {
                    continue; // 파괴 적용됨: 새 전달 없음(SparksRuntime 2.6절)
                }
            }

            const BytecodeModule& bytecode = connection.module->Module();
            const BytecodeHandler& handler = bytecode.handlers[connection.handler];
            const BytecodeFunction& function = bytecode.functions[handler.function];
            // 재진입(SL 6.1절 SD11): 같은 발행자로 시작된 이 handler 실행이 정지해 있으면
            // `@skipWhileBusy`는 새 이벤트를 버리고(횟수를 센다) `@restart`는 그 실행을 취소한다.
            if (handler.reentry != BytecodeReentry::None) {
                const uint32 busy = FindBusy(connection.subscriber, connection.module,
                                             connection.handler, item.publisher);
                if (busy != NoBytecodeIndex) {
                    if (handler.reentry == BytecodeReentry::SkipWhileBusy) {
                        ++skippedWhileBusy_;
                        TraceSkip(connection.subscriber, VmTraceSkip::BusyHandler,
                                  connection.module, handler.function);
                        continue;
                    }

                    CancelSuspended(busy);
                }
            }

            // 인자: handler가 선언한 만큼 앞에서부터(배열 원천은 발행한 원소가 첫 Ref 인자).
            uint64 refs[VmEventMaxArguments] = {};
            uint32 refCount = 0;
            refs[refCount++] = instances_[connection.subscriber].handle;
            if (connection.fromArray && refCount < function.parameters[VmEventRefBank]) {
                refs[refCount++] = item.publisher;
            }

            for (uint32 at = 0;
                 at < item.refCount && refCount < function.parameters[VmEventRefBank] &&
                 refCount < VmEventMaxArguments;
                 ++at) {
                // 이월 항목의 죽은 객체 인자는 null로 전달한다(T? — non-null 인자의 폐기는
                // 컴파일러 타입 정보가 필요해 LC6d에서 정한다). 원소 이벤트는 늘 그렇게 한다(56장
                // 7b-D21).
                const uint64 value = itemValues_[item.firstRef + at];
                const bool checked = item.carried || item.element != BytecodeElementEvent::None;
                refs[refCount++] =
                    checked && value != 0 && (host_ == nullptr || !host_->IsAlive(value)) ? 0
                                                                                          : value;
            }

            const uint32 scalarCount = function.parameters[VmEventScalarBank] < item.scalarCount
                                           ? function.parameters[VmEventScalarBank]
                                           : item.scalarCount;
            const uint32 bufferCount = function.parameters[VmEventBufBank] < item.bufferCount
                                           ? function.parameters[VmEventBufBank]
                                           : item.bufferCount;
            // 항목이 주는 것보다 많이 받는 handler는 bytecode가 잘못됐다. 그 handler의 fault로 적고
            // 다음으로 간다(Call의 거부로 두면 전달 전체가 멈춘다).
            if (function.parameters[VmEventScalarBank] > item.scalarCount ||
                function.parameters[VmEventRefBank] > refCount ||
                function.parameters[VmEventBufBank] > item.bufferCount) {
                VmCallResult refused;
                refused.outcome = VmOutcome::Faulted;
                refused.fault.kind = VmFaultKind::ContractViolation;
                refused.fault.module = connection.module;
                refused.fault.function = handler.function;
                NoteFault(connection.subscriber, refused, true);
                continue;
            }

            // 동시 실행 상한: 새 handler 실행을 건너뛰고 센다(fault 아님 — SL 9.3절). 원소 이벤트와
            // Reset의 handler는 멈출 수 없어(7b-D34) 상한을 채우지 않고, 건너뛰면 목록이 어긋난다.
            if (handler.element == BytecodeElementEvent::None &&
                ExecutionsFull(connection.subscriber)) {
                ++skippedExecutions_;
                TraceSkip(connection.subscriber, VmTraceSkip::ExecutionsFull, connection.module,
                          handler.function);
                continue;
            }

            if (handler.element == BytecodeElementEvent::Reset) {
                RestartElementListening(connection.subscriber, *connection.module,
                                        connection.handler);
            }

            currentDepth_ = item.depth;
            currentRoot_ = item.root;
            const uint32 outerInstance = currentInstance_;
            currentInstance_ = connection.subscriber;
            currentPublisher_ = item.publisher;
            currentHandlerModule_ = connection.module;
            currentHandler_ = connection.handler;
            auto called = execution_.Call(
                *connection.module, handler.function,
                Span<const uint64>(itemValues_.Data() + item.firstScalar, scalarCount),
                Span<const uint64>(refs, refCount),
                Span<VmBuffer* const>(itemBuffers_.Data() + item.firstBuffer, bufferCount),
                FragmentLimits(false));
            currentInstance_ = outerInstance;
            SettleWaits(called);
            currentPublisher_ = 0;
            currentHandlerModule_ = nullptr;
            currentHandler_ = NoBytecodeIndex;
            currentDepth_ = 0;
            currentRoot_ = 0;
            if (!called) {
                ReleaseItem(item);
                return Result<void>::Failure(called.Error());
            }

            if (called.Value().outcome == VmOutcome::Faulted) {
                NoteFault(connection.subscriber, called.Value(), true); // 그 실행 트리만 끝
            }

            Delivery delivery;
            delivery.subscriber = instances_[connection.subscriber].handle;
            delivery.module = connection.module;
            delivery.function = handler.function;
            delivery.result = called.Value();
            execution_.ReleaseReturned();
            if (!deliveries_.TryPushBack(delivery)) {
                ReleaseItem(item);
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            currentDepth_ = item.depth;
            currentRoot_ = item.root;
            auto ended = EndFragment();
            currentDepth_ = 0;
            currentRoot_ = 0;
            if (!ended) {
                ReleaseItem(item);
                return ended;
            }
        }

        ReleaseItem(item);
    }

    // 다 비웠으면 저장소를 앞으로 당긴다.
    if (queueHead_ == queue_.Size()) {
        queue_.Clear();
        queueHead_ = 0;
        nativeQueued_ = 0;
        itemValues_.Clear();
        itemBuffers_.Clear();
    }

    return Result<void>::Success();
}

Result<void> VmSession::BeginPhase() noexcept {
    BeginEntry();
    execution_.keepLogs_ = true;
    deliveredInPhase_ = 0;
    // 실행 밖 native 발행(inbox)은 이 단계의 이월 항목이다(d1-D5).
    if (auto moved = MoveInbox(); !moved) {
        execution_.keepLogs_ = false;
        return moved;
    }

    for (usize at = queueHead_; at < queue_.Size(); ++at) {
        queue_[at].carried = true;
    }

    return Result<void>::Success();
}

Result<void> VmSession::OpenPhase() noexcept {
    if (closed_ || execution_.running_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto begun = BeginPhase(); !begun) {
        return begun;
    }

    auto drained = Drain();
    execution_.keepLogs_ = false;
    return drained;
}

bool VmSession::ValuesSame(const VmBuffer* left, const VmBuffer* right) const noexcept {
    return VmValuesEqual(left, right, execution_);
}

bool VmSession::ChangedPublishable(uint64 publisher) const noexcept {
    const uint32 instance = Find(publisher);
    return instance == NoBytecodeIndex || instances_[instance].enabled;
}

Result<void> VmSession::ReadHostField(uint64 object, uint64 binding, Span<uint64> scalars,
                                      Span<uint64> refs, Span<VmBuffer*> buffers) noexcept {
    for (VmBuffer*& buffer : buffers) {
        buffer = nullptr;
    }

    if (closed_ || host_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    VmHostCall call;
    call.binding_ = binding;
    call.scalars_ = scalars;
    call.refs_ = refs;
    call.buffers_ = buffers;
    call.execution_ = &execution_;
    const VmFaultKind fault = host_->GetField(call, object);
    if (fault == VmFaultKind::None && call.Error() == ErrorCode::None) {
        return Result<void>::Success();
    }

    for (VmBuffer*& buffer : buffers) {
        execution_.Release(buffer);
        buffer = nullptr;
    }

    return Result<void>::Failure(call.Error() != ErrorCode::None ? call.Error()
                                                                 : ErrorCode::InvalidArgument);
}

Result<void> VmSession::PostNative(uint64 publisher, const VmEventKey& key,
                                   Span<const uint64> scalars, Span<const uint64> refs,
                                   Span<VmBuffer* const> buffers) noexcept {
    return PostNativeItem(NoBytecodeIndex, publisher, key, scalars, refs, buffers);
}

Result<void> VmSession::PostNativeTo(uint64 subscriber, uint64 publisher, const VmEventKey& key,
                                     Span<const uint64> scalars, Span<const uint64> refs,
                                     Span<VmBuffer* const> buffers) noexcept {
    if (closed_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 instance = subscriber == 0 ? NoBytecodeIndex : Find(subscriber);
    if (instance == NoBytecodeIndex || !instances_[instance].attached) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return PostNativeItem(instance, publisher, key, scalars, refs, buffers);
}

Result<void> VmSession::PostNativeItem(uint32 only, uint64 publisher, const VmEventKey& key,
                                       Span<const uint64> scalars, Span<const uint64> refs,
                                       Span<VmBuffer* const> buffers) noexcept {
    if (closed_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint64 onlySerial = only == NoBytecodeIndex ? 0 : instances_[only].serial;

    if (execution_.running_ || fragmentHook_) {
        // 조각이 부른 native 함수 안의 발행(또는 조각 끝 hook — 18절 e1b): 그 조각 깊이 + 1(전달은
        // 바깥 진입). 상한·연쇄 거부는
        // 엔진발이라 fault가 아니라 버린 수다.
        if (nativeQueued_ >= MaxNativeInboxItems) {
            ++droppedNativeEvents_;
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        if (!AddNativePending(publisher)) {
            ++droppedNativeEvents_;
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        ErrorCode error = ErrorCode::None;
        const uint64 root = currentRoot_ == 0 ? nextRoot_++ : currentRoot_;
        currentRoot_ = root;
        const VmFaultKind fault =
            Enqueue(publisher, key, nullptr, NoBytecodeIndex, currentDepth_ + 1, root, scalars,
                    refs, buffers, error, true);
        if (error != ErrorCode::None) {
            DropNativePending(publisher);
            return Result<void>::Failure(error);
        }

        if (fault != VmFaultKind::None) {
            DropNativePending(publisher);
            ++droppedNativeEvents_;
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        queue_[queue_.Size() - 1].only = only;
        queue_[queue_.Size() - 1].onlySerial = onlySerial;
        return Result<void>::Success();
    }

    if (inbox_.Size() >= MaxNativeInboxItems) {
        ++droppedNativeEvents_;
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (!AddNativePending(publisher)) {
        ++droppedNativeEvents_;
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Item item;
    item.publisher = publisher;
    item.key = key;
    item.native = true;
    item.only = only;
    item.onlySerial = onlySerial;
    item.sequence = ++itemSequence_; // 발행 때 번호(대기의 "등록 뒤 항목" 대조 — d1-D5)
    item.firstScalar = static_cast<uint32>(inboxValues_.Size());
    item.scalarCount = static_cast<uint32>(scalars.Size());
    item.firstRef = item.firstScalar + item.scalarCount;
    item.refCount = static_cast<uint32>(refs.Size());
    item.firstBuffer = static_cast<uint32>(inboxBuffers_.Size());
    item.bufferCount = static_cast<uint32>(buffers.Size());
    if (!inboxValues_.TryAppend(scalars) || !inboxValues_.TryAppend(refs) ||
        !inboxBuffers_.TryAppend(buffers) || !inbox_.TryPushBack(item)) {
        static_cast<void>(inboxValues_.TryResize(item.firstScalar));
        static_cast<void>(inboxBuffers_.TryResize(item.firstBuffer));
        DropNativePending(publisher);
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (VmBuffer* buffer : buffers) {
        execution_.Retain(buffer); // inbox 항목이 참조를 가진다
    }

    return Result<void>::Success();
}

Result<void> VmSession::MoveInbox() noexcept {
    Result<void> status = Result<void>::Success();
    for (Item& entry : inbox_) {
        // 큐의 native 항목도 같은 상한이다(전달 상한보다 많이 발행이 이어져도 쌓이지 않게 — 리뷰
        // M2): 넘치면 버리고 센다.
        if (status && nativeQueued_ >= MaxNativeInboxItems) {
            ++droppedNativeEvents_;
            DropNativePending(entry.publisher);
            continue;
        }

        bool moved = false;
        if (status) {
            ErrorCode error = ErrorCode::None;
            const VmFaultKind fault = Enqueue(
                entry.publisher, entry.key, nullptr, NoBytecodeIndex, 1, nextRoot_++,
                Span<const uint64>(inboxValues_.Data() + entry.firstScalar, entry.scalarCount),
                Span<const uint64>(inboxValues_.Data() + entry.firstRef, entry.refCount),
                Span<VmBuffer* const>(inboxBuffers_.Data() + entry.firstBuffer, entry.bufferCount),
                error, true);
            if (error != ErrorCode::None) {
                status = Result<void>::Failure(error);
            } else if (fault == VmFaultKind::None) {
                queue_[queue_.Size() - 1].sequence = entry.sequence;
                queue_[queue_.Size() - 1].only = entry.only;
                queue_[queue_.Size() - 1].onlySerial = entry.onlySerial;
                moved = true; // 발행자별 수는 inbox에서 큐로 그대로 옮긴다
            }
        }

        if (!status) {
            ++droppedNativeEvents_; // 옮기지 못한 항목(할당 실패)
        }

        if (!moved) {
            DropNativePending(entry.publisher);
        }
    }

    ClearInbox();
    return status;
}

void VmSession::ClearInbox() noexcept {
    for (VmBuffer* buffer : inboxBuffers_) {
        execution_.Release(buffer);
    }

    inbox_.Clear();
    inboxValues_.Clear();
    inboxBuffers_.Clear();
}

Result<void> VmSession::Emit(uint64 publisher, const VmEventKey& key, Span<const uint64> scalars,
                             Span<const uint64> refs, Span<VmBuffer* const> buffers) noexcept {
    if (closed_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (execution_.running_) {
        // 실행 중(native 호출 안)의 발행: 넣기만 한다(LC6b 리뷰 B4 — 전달은 바깥 진입).
        ErrorCode error = ErrorCode::None;
        const uint64 root = currentRoot_ == 0 ? nextRoot_++ : currentRoot_;
        currentRoot_ = root;
        const VmFaultKind fault = Enqueue(publisher, key, nullptr, NoBytecodeIndex,
                                          currentDepth_ + 1, root, scalars, refs, buffers, error);
        return error != ErrorCode::None     ? Result<void>::Failure(error)
               : fault != VmFaultKind::None ? Result<void>::Failure(ErrorCode::CapacityExceeded)
                                            : Result<void>::Success();
    }

    BeginEntry();
    execution_.keepLogs_ = true;
    ErrorCode error = ErrorCode::None;
    const VmFaultKind fault = Enqueue(publisher, key, nullptr, NoBytecodeIndex, 1, nextRoot_++,
                                      scalars, refs, buffers, error);
    Result<void> result = error != ErrorCode::None ? Result<void>::Failure(error)
                          : fault != VmFaultKind::None
                              ? Result<void>::Failure(ErrorCode::CapacityExceeded)
                              : Drain();
    execution_.keepLogs_ = false;
    return result;
}

} // namespace rocks::sparks
