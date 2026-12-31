#include <SparksVm/VmSession.h>

#include <Core/Algorithms.h>
#include <Platform/Fatal.h>
#include <Base/NumericLimits.h>
#include "VmLibrary.h"

// session 객체 교체의 구현이다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.34절 EI6c2b): 클래스
// 재생성이 옛 객체를 새 객체로 바꿀 때 session이 쥔 Ref 값·발행자 key를 바꾸고 handler 경로를 다시
// 푼다. 방문 자리는 VisitRefValues(VmSessionVisit.cpp)와 같다.

namespace rocks::sparks {

namespace {

constexpr uint8 RemapRefBank = static_cast<uint8>(BytecodeBank::Ref);
constexpr uint8 RemapBufBank = static_cast<uint8>(BytecodeBank::Buf);
constexpr uint32 RemapNoElement = NumericLimits<uint32>::Max();
// Map·Set key slot 수 상한이다(배치 표지의 5비트).
constexpr uint32 RemapMaxKeySlots = 32;

bool RemapFromLess(const VmObjectRemap& left, const VmObjectRemap& right) noexcept {
    return left.from < right.from;
}

bool RemapToLess(const VmObjectRemap& left, const VmObjectRemap& right) noexcept {
    return left.to < right.to;
}

// from으로 정렬한 표다.
struct RemapTable {
    Span<const VmObjectRemap> sorted;

    // value가 바뀌면 그 새 값, 아니면 value다(0과 대기 handle은 그대로).
    uint64 Map(uint64 value) const noexcept {
        if (value == 0 || IsVmWaitHandle(value)) {
            return value;
        }

        usize low = 0;
        usize high = sorted.Size();
        while (low < high) {
            const usize middle = low + (high - low) / 2;
            if (sorted[middle].from < value) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        return low < sorted.Size() && sorted[low].from == value ? sorted[low].to : value;
    }
};

// remaps를 검사하고 from 순으로 정렬한 사본을 out에 둔다(c2b-D1).
Result<void> SortRemaps(Span<const VmObjectRemap> remaps, Array<VmObjectRemap>& out) noexcept {
    if (remaps.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const VmObjectRemap& remap : remaps) {
        if (remap.from == 0 || remap.to == 0 || remap.from == remap.to ||
            IsVmWaitHandle(remap.from) || IsVmWaitHandle(remap.to)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (auto appended = out.TryAppend(remaps); !appended) {
        return appended;
    }

    // to 중복(두 객체를 하나로 합침 — Map·Set key가 겹친다)을 거른다.
    algo::Sort(out.View(), &RemapToLess);
    for (usize index = 1; index < out.Size(); ++index) {
        if (out[index - 1].to == out[index].to) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    algo::Sort(out.View(), &RemapFromLess);
    const RemapTable table{out.View()};
    for (usize index = 0; index < out.Size(); ++index) {
        if ((index > 0 && out[index - 1].from == out[index].from) ||
            table.Map(out[index].to) != out[index].to) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

bool BufferCollides(const VmBuffer* buffer, const RemapTable& table) noexcept;

bool SlotsCollide(const uint64* slots, uint32 count, uint8 bank, const RemapTable& table) noexcept {
    for (uint32 at = 0; bank == RemapBufBank && at < count; ++at) {
        if (BufferCollides(reinterpret_cast<const VmBuffer*>(static_cast<usize>(slots[at])),
                           table)) {
            return true;
        }
    }

    return false;
}

// Map·Set의 Ref key를 바꾸면 다른 key와 같아지는지다(자식 버퍼 재귀 — 바꾸기 전 검사).
bool BufferCollides(const VmBuffer* buffer, const RemapTable& table) noexcept {
    if (buffer == nullptr) {
        return false;
    }

    switch (buffer->kind) {
    case VmBufferKind::Array:
    case VmBufferKind::Map:
    case VmBufferKind::Set:
    case VmBufferKind::NetArray: {
        const bool hashed = VmIsHashed(buffer->kind) && buffer->keyBank == RemapRefBank;
        for (uint32 index = 0; index < buffer->count; ++index) {
            const uint64* element = VmContainerElement(buffer, index);
            if (SlotsCollide(element, buffer->keySlots, buffer->keyBank, table) ||
                SlotsCollide(element + buffer->keySlots, buffer->valueSlots, buffer->valueBank,
                             table)) {
                return true;
            }

            if (!hashed || buffer->keySlots > RemapMaxKeySlots) {
                continue;
            }

            uint64 next[RemapMaxKeySlots] = {};
            bool changed = false;
            for (uint32 slot = 0; slot < buffer->keySlots; ++slot) {
                next[slot] = table.Map(element[slot]);
                changed = changed || next[slot] != element[slot];
            }

            if (!changed) {
                continue;
            }

            // 바뀐 key와 같은 key가 이미 있거나(그 원소는 from을 담지 않아 그대로다) 다른 바뀐
            // 원소의 새 key와 같으면 겹친다.
            if (detail::VmContainerFind(const_cast<VmBuffer*>(buffer), next) != RemapNoElement) {
                return true;
            }

            for (uint32 other = index + 1; other < buffer->count; ++other) {
                const uint64* key = VmContainerElement(buffer, other);
                bool same = true;
                for (uint32 slot = 0; slot < buffer->keySlots && same; ++slot) {
                    same = table.Map(key[slot]) == next[slot];
                }

                if (same) {
                    return true;
                }
            }
        }

        return false;
    }
    case VmBufferKind::Struct:
        for (uint32 index = 0; index < VmStructChildCount(buffer); ++index) {
            if (BufferCollides(VmStructChildAt(buffer, index), table)) {
                return true;
            }
        }

        return false;
    case VmBufferKind::Result:
        return SlotsCollide(reinterpret_cast<const uint64*>(buffer->Bytes()) + 1, buffer->count - 1,
                            buffer->valueBank, table);
    case VmBufferKind::String:
    case VmBufferKind::TagSet:
    case VmBufferKind::Text:
        break;
    }

    return false;
}

uint32 RemapBuffer(VmBuffer* buffer, const RemapTable& table) noexcept;

uint32 RemapValue(uint64& value, const RemapTable& table) noexcept {
    const uint64 next = table.Map(value);
    if (next == value) {
        return 0;
    }

    value = next;
    return 1;
}

uint32 RemapSlots(uint64* slots, uint32 count, uint8 bank, const RemapTable& table) noexcept {
    uint32 changed = 0;
    for (uint32 at = 0; at < count; ++at) {
        if (bank == RemapRefBank) {
            changed += RemapValue(slots[at], table);
        } else if (bank == RemapBufBank) {
            changed +=
                RemapBuffer(reinterpret_cast<VmBuffer*>(static_cast<usize>(slots[at])), table);
        }
    }

    return changed;
}

// 버퍼 안의 Ref 값을 바꾼다(배치는 VisitBufferRefs와 같다). Map·Set의 key가 바뀌면 색인을 다시
// 만든다(겹침은 BufferCollides가 먼저 걸렀다).
uint32 RemapBuffer(VmBuffer* buffer, const RemapTable& table) noexcept {
    if (buffer == nullptr) {
        return 0;
    }

    uint32 changed = 0;
    switch (buffer->kind) {
    case VmBufferKind::Array:
    case VmBufferKind::Map:
    case VmBufferKind::Set:
    case VmBufferKind::NetArray: {
        uint32 keys = 0;
        for (uint32 index = 0; index < buffer->count; ++index) {
            uint64* element = const_cast<uint64*>(VmContainerElement(buffer, index));
            keys += RemapSlots(element, buffer->keySlots, buffer->keyBank, table);
            changed += RemapSlots(element + buffer->keySlots, buffer->valueSlots, buffer->valueBank,
                                  table);
        }

        if (keys != 0 && VmIsHashed(buffer->kind)) {
            detail::VmContainerReindex(buffer);
        }

        changed += keys;
        break;
    }
    case VmBufferKind::Struct: {
        const Span<const uint64> refs = VmStructRefs(buffer);
        uint64* first = const_cast<uint64*>(refs.Data());
        for (usize at = 0; at < refs.Size(); ++at) {
            changed += RemapValue(first[at], table);
        }

        for (uint32 index = 0; index < VmStructChildCount(buffer); ++index) {
            changed += RemapBuffer(const_cast<VmBuffer*>(VmStructChildAt(buffer, index)), table);
        }

        break;
    }
    case VmBufferKind::Result:
        changed += RemapSlots(reinterpret_cast<uint64*>(buffer->Bytes()) + 1, buffer->count - 1,
                              buffer->valueBank, table);
        break;
    case VmBufferKind::String:
    case VmBufferKind::TagSet:
    case VmBufferKind::Text:
        break;
    }

    return changed;
}

bool BuffersCollide(Span<VmBuffer* const> buffers, const RemapTable& table) noexcept {
    for (const VmBuffer* buffer : buffers) {
        if (BufferCollides(buffer, table)) {
            return true;
        }
    }

    return false;
}

uint32 RemapValues(Span<uint64> values, const RemapTable& table) noexcept {
    uint32 changed = 0;
    for (uint64& value : values) {
        changed += RemapValue(value, table);
    }

    return changed;
}

uint32 RemapBuffers(Span<VmBuffer* const> buffers, const RemapTable& table) noexcept {
    uint32 changed = 0;
    for (VmBuffer* buffer : buffers) {
        changed += RemapBuffer(buffer, table);
    }

    return changed;
}

} // namespace

Result<void> VmSession::RemapObjects(Span<const VmObjectRemap> remaps,
                                     VmRemapReport& report) noexcept {
    report = VmRemapReport{};
    if (execution_.running_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (deferEventRemovals_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (closed_) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    Array<VmObjectRemap> sorted(*allocator_);
    if (auto checked = SortRemaps(remaps, sorted); !checked) {
        return checked;
    }

    const RemapTable table{sorted.View()};
    // 값 자리(VisitRefValues와 같다 — 보관한 반환 값의 scalar slot은 bank를 몰라 뺀다)를 refs·
    // buffers 콜백으로 돈다.
    const auto eachHeld = [&](auto&& refs, auto&& buffers) noexcept {
        for (Instance& instance : instances_) {
            refs(Span<uint64>(instance.refs.Data(), instance.refs.Size()));
            buffers(Span<VmBuffer* const>(instance.buffers.View()));
        }

        for (Suspended& entry : suspended_) {
            if (entry.live) {
                refs(Span<uint64>(entry.refs.Data(), entry.refs.Size()));
                buffers(Span<VmBuffer* const>(entry.buffers.View()));
            }
        }

        for (Wait& wait : waits_) {
            if (wait.used && wait.kind == WaitKind::Load) {
                refs(Span<uint64>(&wait.loadValue, 1));
                buffers(Span<VmBuffer* const>(&wait.loadBuffer, 1));
            }
        }

        for (usize at = queueHead_; at < queue_.Size(); ++at) {
            const Item& item = queue_[at];
            refs(Span<uint64>(itemValues_.Data() + item.firstRef, item.refCount));
            buffers(
                Span<VmBuffer* const>(itemBuffers_.Data() + item.firstBuffer, item.bufferCount));
        }

        for (const Item& item : waitingRpcs_) {
            if (item.publisher != 0) {
                refs(Span<uint64>(waitingValues_.Data() + item.firstRef, item.refCount));
                buffers(Span<VmBuffer* const>(waitingBuffers_.Data() + item.firstBuffer,
                                              item.bufferCount));
            }
        }

        for (const Launch& launch : launches_) {
            if (launch.live) {
                refs(Span<uint64>(launchValues_.Data() + launch.firstValue + launch.scalarCount,
                                  launch.refCount));
                buffers(Span<VmBuffer* const>(launchBuffers_.Data() + launch.firstBuffer,
                                              launch.bufferCount));
            }
        }

        for (const Item& item : inbox_) {
            refs(Span<uint64>(inboxValues_.Data() + item.firstRef, item.refCount));
            buffers(
                Span<VmBuffer* const>(inboxBuffers_.Data() + item.firstBuffer, item.bufferCount));
        }

        buffers(Span<VmBuffer* const>(execution_.returnedBuffers_.View()));
    };

    // 검사(바꾸기 전): Map·Set의 Ref key가 겹치면 아무것도 바꾸지 않는다.
    bool collides = false;
    eachHeld([](Span<uint64>) noexcept {},
             [&](Span<VmBuffer* const> buffers) noexcept {
                 collides = collides || BuffersCollide(buffers, table);
             });
    if (collides) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // native 항목의 발행자별 수(HasNativeItems)를 새 발행자로 옮길 자리를 미리 잡는다.
    if (auto reserved = nativePending_.Reserve(nativePending_.Count() + sorted.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = ReserveWaitingRoots(); !reserved) {
        return reserved;
    }

    // 값(c2b-D2 — 실패하지 않는다).
    eachHeld([&](Span<uint64> values) noexcept { report.values += RemapValues(values, table); },
             [&](Span<VmBuffer* const> buffers) noexcept {
                 report.values += RemapBuffers(buffers, table);
             });

    // 발행자 key(c2b-D3): 큐·수신함 항목과 정지 실행 재진입 key는 바로 바꾼다.
    for (usize at = queueHead_; at < queue_.Size(); ++at) {
        report.items += RemapValue(queue_[at].publisher, table);
    }

    for (Item& item : waitingRpcs_) {
        report.items += RemapValue(item.publisher, table);
        static_cast<void>(RemapValue(item.waitingRoot, table));
    }

    RecountWaitingRoots();

    for (Item& item : inbox_) {
        report.items += RemapValue(item.publisher, table);
    }

    for (const VmObjectRemap& pair : sorted) {
        const uint32* count = nativePending_.Find(pair.from);
        if (count == nullptr) {
            continue;
        }

        const uint32 moved = *count;
        static_cast<void>(nativePending_.Erase(pair.from));
        auto slot = nativePending_.FindOrAdd(pair.to, uint32{0});
        if (!slot) {
            platform::Fatal("Reserved Sparks native pending counts could not take a remap");
        }

        *slot.Value().value += moved;
    }

    for (Suspended& entry : suspended_) {
        if (entry.live) {
            static_cast<void>(RemapValue(entry.publisher, table));
        }
    }

    // 연결·이벤트 대기: host가 묶은 엔진 Event면 새 발행자 연결 통지 뒤 옛 발행자 해제 통지다.
    // 청취 수는 끝에 다시 센다(통지 실패로 멈춰도 바꾼 만큼 맞는다).
    Result<void> status = Result<void>::Success();
    for (Connection& connection : connections_) {
        const uint64 next = table.Map(connection.publisher);
        if (next == connection.publisher) {
            continue;
        }

        if (connection.binding != 0 && host_ != nullptr) {
            status = host_->OnEventConnected(next, connection.subscriberHandle, connection.binding,
                                             connection.key);
            if (!status) {
                break;
            }

            host_->OnEventDisconnected(connection.publisher, connection.subscriberHandle,
                                       connection.binding);
        }

        connection.publisher = next;
        ++report.connections;
    }

    for (usize index = 0; index < waits_.Size() && status; ++index) {
        Wait& wait = waits_[index];
        if (!wait.used || wait.kind != WaitKind::Event) {
            continue;
        }

        const uint64 next = table.Map(wait.publisher);
        if (next == wait.publisher) {
            continue;
        }

        if (wait.noticed && host_ != nullptr) {
            status = host_->OnEventConnected(next, wait.subscriber, wait.binding, wait.key);
            if (!status) {
                break;
            }

            host_->OnEventDisconnected(wait.publisher, wait.subscriber, wait.binding);
        }

        wait.publisher = next;
        ++report.waits;
    }

    RecountListeners();
    if (!status) {
        return status;
    }

    // 경로 다시 풀기(c2b-D4): 지우기를 모두 한 뒤 더한다. Changed는 내지 않는다.
    const uint8 phases[] = {ConnectRemove, ConnectAdd};
    for (const uint8 phase : phases) {
        for (usize instance = 0; instance < instances_.Size(); ++instance) {
            const Instance& entry = instances_[instance];
            if (!entry.attached || !entry.enabled) {
                continue;
            }

            if (auto connected =
                    Connect(static_cast<uint32>(instance), nullptr, NoBytecodeIndex, phase);
                !connected) {
                return connected;
            }
        }
    }

    return Result<void>::Success();
}

Result<uint32> VmSession::RemapInitialRefValues(VmInitialValues& values,
                                                Span<const VmObjectRemap> remaps) const noexcept {
    Array<VmObjectRemap> sorted(*allocator_);
    if (auto checked = SortRemaps(remaps, sorted); !checked) {
        return Result<uint32>::Failure(checked.Error());
    }

    const RemapTable table{sorted.View()};
    if (BuffersCollide(values.buffers.View(), table) ||
        BuffersCollide(values.componentBuffers.View(), table)) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    uint32 changed = RemapValues(Span<uint64>(values.refs.Data(), values.refs.Size()), table);
    changed += RemapBuffers(values.buffers.View(), table);
    // 초안 쓰기 값은 쓰기의 bank가 Ref인 자리만 바꾼다(Scalar 값과 섞여 있다). Buf 쓰기는 버퍼다.
    for (const VmComponentWrite& write : values.componentWrites) {
        if (write.bank == RemapRefBank && write.at + write.slots <= values.componentValues.Size()) {
            changed += RemapValues(
                Span<uint64>(values.componentValues.Data() + write.at, write.slots), table);
        }
    }

    changed += RemapBuffers(values.componentBuffers.View(), table);
    return Result<uint32>::Success(changed);
}

} // namespace rocks::sparks
