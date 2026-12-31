#include <SparksVm/VmSession.h>

// session 값 방문의 구현이다(Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.5절 a1-D5): host가
// 표시 회수(에셋 값의 상주 유지 — EI4-D4)에 쓰도록 session이 쥔 모든 Ref 값을 방문한다.

namespace rocks::sparks {

namespace {

constexpr uint8 VisitRefBank = static_cast<uint8>(BytecodeBank::Ref);
constexpr uint8 VisitBufBank = static_cast<uint8>(BytecodeBank::Buf);

void VisitBufferRefs(const VmBuffer* buffer, VmSession::RefVisitor visit, void* context) noexcept;

// 값 하나를 방문한다. 0과 session 대기 handle(IsVmWaitHandle — session 안 번호라 host 값이
// 아니다)은 건너뛴다.
void VisitRefValue(uint64 value, VmSession::RefVisitor visit, void* context) noexcept {
    if (value != 0 && !IsVmWaitHandle(value)) {
        visit(context, value);
    }
}

void VisitSlots(const uint64* slots, uint32 count, uint8 bank, VmSession::RefVisitor visit,
                void* context) noexcept {
    for (uint32 at = 0; at < count; ++at) {
        if (bank == VisitRefBank) {
            VisitRefValue(slots[at], visit, context);
        } else if (bank == VisitBufBank) {
            VisitBufferRefs(reinterpret_cast<const VmBuffer*>(static_cast<usize>(slots[at])), visit,
                            context);
        }
    }
}

void VisitRefSpan(Span<const uint64> values, VmSession::RefVisitor visit, void* context) noexcept {
    for (const uint64 value : values) {
        VisitRefValue(value, visit, context);
    }
}

void VisitBufferSpan(Span<VmBuffer* const> buffers, VmSession::RefVisitor visit,
                     void* context) noexcept {
    for (const VmBuffer* buffer : buffers) {
        VisitBufferRefs(buffer, visit, context);
    }
}

// 버퍼 안의 Ref 값을 방문한다(자식 버퍼는 재귀 — 깊이는 값 타입의 중첩 깊이다). 배치는
// VmExecution::Release와 같다: 컨테이너는 원소마다 key slot 뒤 값 slot, struct는 Scalar·Ref·Buf
// 구역, Result는 0번 코드 뒤 값 slot이다.
void VisitBufferRefs(const VmBuffer* buffer, VmSession::RefVisitor visit, void* context) noexcept {
    if (buffer == nullptr) {
        return;
    }

    const uint64* payload = reinterpret_cast<const uint64*>(buffer->Bytes());
    switch (buffer->kind) {
    case VmBufferKind::Array:
    case VmBufferKind::Map:
    case VmBufferKind::Set:
    case VmBufferKind::NetArray:
        for (uint32 index = 0; index < buffer->count; ++index) {
            const uint64* element = VmContainerElement(buffer, index);
            VisitSlots(element, buffer->keySlots, buffer->keyBank, visit, context);
            VisitSlots(element + buffer->keySlots, buffer->valueSlots, buffer->valueBank, visit,
                       context);
        }

        break;
    case VmBufferKind::Struct:
        VisitRefSpan(VmStructRefs(buffer), visit, context);
        for (uint32 index = 0; index < VmStructChildCount(buffer); ++index) {
            VisitBufferRefs(VmStructChildAt(buffer, index), visit, context);
        }

        break;
    case VmBufferKind::Result:
        VisitSlots(payload + 1, buffer->count - 1, buffer->valueBank, visit, context);
        break;
    case VmBufferKind::String:
    case VmBufferKind::TagSet:
    case VmBufferKind::Text:
        break;
    }
}

} // namespace

Result<void> VmSession::VisitRefValues(RefVisitor visit, void* context) const noexcept {
    if (visit == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 실행 조각의 레지스터는 방문하지 않는다: 실행 중에는 완전하지 않다.
    if (execution_.running_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    for (const Instance& instance : instances_) {
        VisitRefSpan(instance.refs.View(), visit, context);
        VisitBufferSpan(instance.buffers.View(), visit, context);
    }

    for (const Suspended& entry : suspended_) {
        if (entry.live) {
            VisitRefSpan(entry.refs.View(), visit, context);
            VisitBufferSpan(entry.buffers.View(), visit, context);
        }
    }

    for (const Wait& wait : waits_) {
        if (wait.used && wait.kind == WaitKind::Load) {
            VisitRefValue(wait.loadValue, visit, context);
            VisitBufferRefs(wait.loadBuffer, visit, context);
        }
    }

    for (usize at = queueHead_; at < queue_.Size(); ++at) {
        const Item& item = queue_[at];
        VisitRefSpan(Span<const uint64>(itemValues_.Data() + item.firstRef, item.refCount), visit,
                     context);
        VisitBufferSpan(
            Span<VmBuffer* const>(itemBuffers_.Data() + item.firstBuffer, item.bufferCount), visit,
            context);
    }

    for (const Item& item : waitingRpcs_) {
        if (item.publisher != 0) {
            VisitRefSpan(Span<const uint64>(waitingValues_.Data() + item.firstRef, item.refCount),
                         visit, context);
            VisitBufferSpan(
                Span<VmBuffer* const>(waitingBuffers_.Data() + item.firstBuffer, item.bufferCount),
                visit, context);
        }
    }

    for (const Launch& launch : launches_) {
        if (launch.live) {
            VisitRefSpan(
                Span<const uint64>(launchValues_.Data() + launch.firstValue + launch.scalarCount,
                                   launch.refCount),
                visit, context);
            VisitBufferSpan(Span<VmBuffer* const>(launchBuffers_.Data() + launch.firstBuffer,
                                                  launch.bufferCount),
                            visit, context);
        }
    }

    for (const Item& item : inbox_) {
        VisitRefSpan(Span<const uint64>(inboxValues_.Data() + item.firstRef, item.refCount), visit,
                     context);
        VisitBufferSpan(
            Span<VmBuffer* const>(inboxBuffers_.Data() + item.firstBuffer, item.bufferCount), visit,
            context);
    }

    // 보관한 반환 값: slot의 bank는 함수 표에 있어 여기서는 모른다 — 모두 Ref로 본다(보수적: 값을
    // 더 오래 살릴 뿐 일찍 놓지 않는다).
    VisitRefSpan(execution_.returned_.View(), visit, context);
    VisitBufferSpan(execution_.returnedBuffers_.View(), visit, context);
    return Result<void>::Success();
}

Result<void> VmSession::VisitInitialRefValues(const VmInitialValues& values, RefVisitor visit,
                                              void* context) noexcept {
    if (visit == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    VisitRefSpan(values.refs.View(), visit, context);
    VisitBufferSpan(values.buffers.View(), visit, context);
    VisitRefSpan(values.componentValues.View(), visit, context);
    VisitBufferSpan(values.componentBuffers.View(), visit, context);
    return Result<void>::Success();
}

} // namespace rocks::sparks
