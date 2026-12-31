#include <Core/Containers/HashMap.h>
#include <SparksVm/VmSession.h>
#include "VmLibrary.h"
#include "VmValues.h"

// 표준 복제 컨테이너의 원소 이벤트다(Docs/Design/ScriptRuntime/56-EI7b.ko.md 56.6절, EI7b2a).
// 조각이 끝나면 필드의 시작 값과 끝 값을 원소 ID(NetMap·NetSet은 key)로 짝지어 지움·더함·바뀜을
// 가르고 큐에 넣는다. 다 넣지 못하면 하나도 넣지 않고 Reset을 낸다.

namespace rocks::sparks {

namespace {

constexpr uint32 ElementScalarBank = static_cast<uint32>(BytecodeBank::Scalar);
constexpr uint32 ElementRefBank = static_cast<uint32>(BytecodeBank::Ref);
constexpr uint32 ElementBufBank = static_cast<uint32>(BytecodeBank::Buf);
constexpr uint32 NoElement = NumericLimits<uint32>::Max();

const VmBuffer* ElementChild(uint64 bits) noexcept {
    return reinterpret_cast<const VmBuffer*>(static_cast<usize>(bits));
}

uint32 ElementCount(const VmBuffer* buffer) noexcept {
    return buffer == nullptr ? 0 : buffer->count;
}

bool SlotsSame(const uint64* left, const uint64* right, uint32 slots, uint32 bank,
               const VmExecution& execution) noexcept {
    for (uint32 slot = 0; slot < slots; ++slot) {
        if (bank == ElementBufBank
                ? !VmValuesSame(ElementChild(left[slot]), ElementChild(right[slot]), execution)
                : left[slot] != right[slot]) {
            return false;
        }
    }

    return true;
}

// 필드의 시작 값과 끝 값이다. 둘은 같은 필드의 값이라 원소 배치가 같다.
class ElementComparison final {
public:
    ElementComparison(const VmBuffer* start, const VmBuffer* end, const VmExecution& execution,
                      Allocator& allocator) noexcept
        : start_(start), end_(end), execution_(execution), startIds_(allocator),
          endIds_(allocator) {
    }

    // 다른 원소마다 visit(종류, 원소 번호)를 부른다. Removed의 번호는 시작 값, 나머지는 끝 값의
    // 것이다. Removed·Added·Changed 순서이고 저마다 버퍼의 순서다. visit이 거짓이면 멈추고 거짓을
    // 돌려준다. 짝을 찾을 메모리가 없어도 거짓이다.
    template <class Visit>
    bool Walk(Visit&& visit) noexcept {
        const uint32 startCount = ElementCount(start_);
        const uint32 endCount = ElementCount(end_);
        // 배치가 다른 값은 견줄 수 없다. 컴파일러는 한 필드에 한 배치만 쓰지만 bytecode는 다른
        // 배치의 버퍼도 쓸 수 있다.
        if (startCount != 0 && endCount != 0 && !SameLayout()) {
            return false;
        }

        // 앞에서부터 같은 자리에 같은 원소가 있는 구간은 짝을 찾지 않는다(고치기와 끝에 더하기).
        uint32 aligned = 0;
        while (aligned < startCount && aligned < endCount && SameKey(aligned, aligned)) {
            ++aligned;
        }

        if ((aligned < startCount && !Index(end_, aligned, endIds_)) ||
            (aligned < endCount && !Index(start_, aligned, startIds_))) {
            return false;
        }

        for (uint32 element = aligned; element < startCount; ++element) {
            if (Find(end_, endIds_, start_, element) == NoElement &&
                !visit(BytecodeElementEvent::Removed, element)) {
                return false;
            }
        }

        for (uint32 element = aligned; element < endCount; ++element) {
            if (Find(start_, startIds_, end_, element) == NoElement &&
                !visit(BytecodeElementEvent::Added, element)) {
                return false;
            }
        }

        for (uint32 element = 0; element < endCount; ++element) {
            const uint32 before =
                element < aligned ? element : Find(start_, startIds_, end_, element);
            if (before != NoElement && !SameValue(before, element) &&
                !visit(BytecodeElementEvent::Changed, element)) {
                return false;
            }
        }

        return true;
    }

private:
    bool SameLayout() const noexcept {
        return start_->kind == end_->kind && start_->keyBank == end_->keyBank &&
               start_->keySlots == end_->keySlots && start_->valueBank == end_->valueBank &&
               start_->valueSlots == end_->valueSlots;
    }

    bool SameKey(uint32 before, uint32 after) const noexcept {
        return SlotsSame(VmContainerElement(start_, before), VmContainerElement(end_, after),
                         end_->keySlots, end_->keyBank, execution_);
    }

    bool SameValue(uint32 before, uint32 after) const noexcept {
        return SlotsSame(VmContainerElement(start_, before) + start_->keySlots,
                         VmContainerElement(end_, after) + end_->keySlots, end_->valueSlots,
                         end_->valueBank, execution_);
    }

    // NetArray의 first번부터의 원소를 ID로 찾게 한다(Map·Set은 자기 색인이 있다).
    static bool Index(const VmBuffer* buffer, uint32 first, HashMap<uint64, uint32>& ids) noexcept {
        if (buffer == nullptr || VmIsHashed(buffer->kind)) {
            return true;
        }

        if (!ids.Reserve(buffer->count - first)) {
            return false;
        }

        for (uint32 element = first; element < buffer->count; ++element) {
            if (!ids.FindOrAdd(*VmContainerElement(buffer, element), element)) {
                return false;
            }
        }

        return true;
    }

    // from의 element번째 원소와 짝인 buffer의 원소다(없으면 NoElement).
    static uint32 Find(const VmBuffer* buffer, const HashMap<uint64, uint32>& ids,
                       const VmBuffer* from, uint32 element) noexcept {
        const uint64* key = VmContainerElement(from, element);
        if (buffer == nullptr || VmIsHashed(buffer->kind)) {
            return detail::VmContainerFind(buffer, key);
        }

        const uint32* found = ids.Find(*key);
        return found == nullptr ? NoElement : *found;
    }

    const VmBuffer* start_;
    const VmBuffer* end_;
    const VmExecution& execution_;
    HashMap<uint64, uint32> startIds_;
    HashMap<uint64, uint32> endIds_;
};

} // namespace

bool VmNetValuesSame(const VmBuffer* left, const VmBuffer* right, const VmExecution& execution,
                     Allocator& allocator) noexcept {
    if (left == right) {
        return true;
    }

    // 원소 수가 다르면 짝이 없는 원소가 있다.
    return ElementCount(left) == ElementCount(right) &&
           ElementComparison(left, right, execution, allocator)
               .Walk([](BytecodeElementEvent, uint32) noexcept { return false; });
}

bool VmSession::WatchesField(const BytecodeModule& module,
                             const BytecodeHandler& handler) noexcept {
    return handler.eventRef == NoBytecodeIndex && handler.pathCount > 0 &&
           (handler.element != BytecodeElementEvent::None ||
            module.String(handler.event) == "Changed");
}

bool VmSession::IsNetContainer(uint32 instance, uint32 at) const noexcept {
    // 저장소는 기반 클래스의 구역부터 이어진다.
    const VmLinkedModule* modules[MaxBaseDepth] = {};
    uint32 classes[MaxBaseDepth] = {};
    uint32 start = 0;
    for (uint32 depth = Chain(instance, modules, classes); depth > 0; --depth) {
        const BytecodeModule& module = modules[depth - 1]->Module();
        const BytecodeClass& entry = module.classes[classes[depth - 1]];
        const uint32 slots = entry.slots[ElementBufBank];
        if (at >= start + slots) {
            start += slots;
            continue;
        }

        for (uint32 field = entry.firstField; field < entry.firstField + entry.fieldCount;
             ++field) {
            const BytecodeTypeField& declared = module.classFields[field];
            if (declared.bank == ElementBufBank && start + declared.offset == at) {
                return BytecodeNetContainerOf(module.String(declared.type)) !=
                       BytecodeNetContainer::None;
            }
        }

        return false;
    }

    return false;
}

Result<void> VmSession::StartElementListening(uint32 instance) noexcept {
    for (Connection& connection : connections_) {
        if (connection.subscriber != instance || connection.element == BytecodeElementEvent::None ||
            connection.element == BytecodeElementEvent::Reset) {
            continue;
        }

        connection.activeSince = itemSequence_;
        connection.missed = false; // `on Enable`이 지금 값을 읽었다
        // 꺼지기 전에 둔 값은 낡았다.
        for (usize at = baselines_.Size(); at > 0; --at) {
            if (baselines_[at - 1].connection == connection.order) {
                execution_.Release(baselines_[at - 1].value);
                static_cast<void>(baselines_.TryRemoveAt(at - 1)); // 줄이기는 실패하지 않는다
            }
        }

        // 이 조각이 이미 쓴 필드만 둔다. 아직 쓰지 않은 필드는 첫 쓰기의 시작 값이 지금 값이다.
        for (const Write& write : writes_) {
            if (!write.elements || !write.reserved || !(write.key == connection.key) ||
                instances_[write.instance].handle != connection.publisher) {
                continue;
            }

            Baseline baseline;
            baseline.instance = write.instance;
            baseline.at = write.at;
            baseline.connection = connection.order;
            baseline.value = instances_[write.instance].buffers[write.at];
            if (auto pushed = baselines_.TryPushBack(baseline); !pushed) {
                return Result<void>::Failure(pushed.Error());
            }

            execution_.Retain(baseline.value);
            break;
        }
    }

    return Result<void>::Success();
}

void VmSession::RestartElementListening(uint32 instance, const VmLinkedModule& module,
                                        uint32 handler) noexcept {
    // 경로가 배열이면 이 handler의 연결이 여럿이다.
    for (const Connection& reset : connections_) {
        if (reset.subscriber != instance || reset.module != &module || reset.handler != handler) {
            continue;
        }

        for (Connection& connection : connections_) {
            if (connection.subscriber == instance && connection.publisher == reset.publisher &&
                connection.element != BytecodeElementEvent::None && connection.key == reset.key) {
                connection.activeSince = itemSequence_;
            }
        }
    }
}

void VmSession::NoteMissedElements(uint32 instance, const VmEventKey& key) noexcept {
    const uint64 publisher = instances_[instance].handle;
    if (!HasListeners(publisher)) {
        return;
    }

    for (Connection& connection : connections_) {
        if (connection.publisher == publisher && connection.element != BytecodeElementEvent::None &&
            connection.key == key) {
            connection.missed = true;
            // 꺼진 발행자의 것은 다시 켜질 때 살핀다.
            missedElements_ = missedElements_ || instances_[instance].enabled;
        }
    }
}

Result<void> VmSession::SendMissedResets() noexcept {
    missedElements_ = false;
    for (usize at = 0; at < connections_.Size(); ++at) {
        const Connection connection = connections_[at];
        if (!connection.missed) {
            continue;
        }

        const uint32 owner = Find(connection.publisher);
        if (owner != NoBytecodeIndex && !instances_[owner].enabled) {
            continue; // 발행자가 다시 켜질 때 낸다
        }

        connections_[at].missed = false;
        // 꺼진 구독자는 다시 켜질 때 스스로 읽는다.
        if (owner == NoBytecodeIndex || !connection.active ||
            connection.element != BytecodeElementEvent::Reset) {
            continue;
        }

        if (auto queued = QueueForHandler(connection.subscriber, *connection.module,
                                          connection.handler, connection.key);
            !queued) {
            return queued;
        }
    }

    return Result<void>::Success();
}

void VmSession::DropBaselines(uint32 instance) noexcept {
    usize kept = 0;
    for (usize at = 0; at < baselines_.Size(); ++at) {
        const Baseline baseline = baselines_[at];
        if (instance == NoBytecodeIndex || baseline.instance == instance) {
            execution_.Release(baseline.value);
        } else {
            baselines_[kept++] = baseline;
        }
    }

    static_cast<void>(baselines_.TryResize(kept));
}

bool VmSession::Receives(const Connection& connection, const Item& item) noexcept {
    switch (item.element) {
    case BytecodeElementEvent::None:
        return connection.element == BytecodeElementEvent::None ||
               (item.reset && connection.element == BytecodeElementEvent::Reset);
    case BytecodeElementEvent::Reset:
        return connection.element == BytecodeElementEvent::Reset;
    case BytecodeElementEvent::Removed:
    case BytecodeElementEvent::Added:
    case BytecodeElementEvent::Changed:
        return connection.element == item.element && connection.activeSince < item.elementSince &&
               (item.onlyConnection == 0 || connection.order == item.onlyConnection);
    case BytecodeElementEvent::Count:
        break;
    }

    return false;
}

bool VmSession::QueueElementEvents(const Write& write, const VmBuffer* start, const VmBuffer* end,
                                   bool same) noexcept {
    const uint64 publisher = instances_[write.instance].handle;
    if (!HasListeners(publisher)) {
        return true;
    }

    const usize firstItem = queue_.Size();
    const usize firstValue = itemValues_.Size();
    const usize firstBuffer = itemBuffers_.Size();
    // 첫 쓰기보다 먼저 활성이 된 연결이 시작 값부터 견준다.
    const uint64 since = queue_[write.item].sequence;
    bool listened[static_cast<usize>(BytecodeElementEvent::Count)] = {};
    bool any = false;
    for (const Connection& connection : connections_) {
        if (connection.active && connection.publisher == publisher &&
            connection.element != BytecodeElementEvent::None &&
            connection.element != BytecodeElementEvent::Reset && connection.activeSince < since &&
            connection.key == write.key) {
            listened[static_cast<usize>(connection.element)] = true;
            any = true;
        }
    }

    const auto push = [&](BytecodeElementEvent event, const VmBuffer* before, uint32 element,
                          uint64 activeBefore, uint64 connection) noexcept {
        return queue_.Size() - firstItem < MaxElementEvents &&
               PushElementEvent(write, event, event == BytecodeElementEvent::Removed ? before : end,
                                element, activeBefore, connection);
    };
    bool complete = same || !any ||
                    ElementComparison(start, end, execution_, *allocator_)
                        .Walk([&](BytecodeElementEvent event, uint32 element) noexcept {
                            return !listened[static_cast<usize>(event)] ||
                                   push(event, start, element, since, 0);
                        });
    // 조각 도중에 켜진 연결은 켜질 때의 값부터 견준다.
    for (usize at = 0; at < baselines_.Size() && complete; ++at) {
        const Baseline baseline = baselines_[at];
        if (baseline.instance != write.instance || baseline.at != write.at) {
            continue;
        }

        const Connection* listener = nullptr;
        for (const Connection& connection : connections_) {
            listener = connection.order == baseline.connection ? &connection : listener;
        }

        if (listener == nullptr || !listener->active) {
            continue;
        }

        const BytecodeElementEvent wanted = listener->element;
        const uint64 activeBefore = listener->activeSince + 1;
        complete = ElementComparison(baseline.value, end, execution_, *allocator_)
                       .Walk([&](BytecodeElementEvent event, uint32 element) noexcept {
                           return event != wanted || push(event, baseline.value, element,
                                                          activeBefore, baseline.connection);
                       });
    }

    if (complete) {
        return true;
    }

    // 넣은 것을 모두 거둔다: 일부만 받은 쪽은 목록이 어긋난 줄 모른다.
    for (usize at = firstItem; at < queue_.Size(); ++at) {
        ReleaseItem(queue_[at]);
    }

    static_cast<void>(queue_.TryResize(firstItem));
    static_cast<void>(itemValues_.TryResize(firstValue));
    static_cast<void>(itemBuffers_.TryResize(firstBuffer));
    return false;
}

bool VmSession::PushElementEvent(const Write& write, BytecodeElementEvent event,
                                 const VmBuffer* source, uint32 element, uint64 since,
                                 uint64 onlyConnection) noexcept {
    uint64 scalars[2 * detail::VmMaxValueSlots] = {};
    uint64 refs[2] = {};
    VmBuffer* buffers[2] = {};
    uint32 counts[BytecodeBankCount] = {};
    const uint64* slots = VmContainerElement(source, element);
    // key 다음 값이다. NetArray의 key는 원소 ID라 넘기지 않는다.
    for (uint32 slot = source->kind == VmBufferKind::NetArray ? source->keySlots : 0;
         slot < uint32(source->keySlots) + source->valueSlots; ++slot) {
        const uint32 bank = slot < source->keySlots ? source->keyBank : source->valueBank;
        if (bank == ElementScalarBank) {
            scalars[counts[bank]++] = slots[slot];
        } else if (bank == ElementRefBank) {
            refs[counts[bank]++] = slots[slot];
        } else {
            buffers[counts[bank]++] = const_cast<VmBuffer*>(ElementChild(slots[slot]));
        }
    }

    // 깊이와 루트는 그 필드의 Changed와 같다.
    const Item& changed = queue_[write.item];
    ErrorCode error = ErrorCode::None;
    const VmFaultKind fault =
        Enqueue(instances_[write.instance].handle, write.key, write.module, NoBytecodeIndex,
                changed.depth, changed.root, Span<const uint64>(scalars, counts[ElementScalarBank]),
                Span<const uint64>(refs, counts[ElementRefBank]),
                Span<VmBuffer* const>(buffers, counts[ElementBufBank]), error);
    if (fault != VmFaultKind::None || error != ErrorCode::None) {
        return false;
    }

    Item& item = queue_[queue_.Size() - 1];
    item.element = event;
    item.elementSince = since;
    item.onlyConnection = onlyConnection;
    return true;
}

void VmSession::ResetQueuedElementEvents() noexcept {
    const Item* last = nullptr;
    for (usize at = queueHead_; at < queue_.Size(); ++at) {
        Item& item = queue_[at];
        if (item.publisher == 0 || item.element == BytecodeElementEvent::None ||
            item.element == BytecodeElementEvent::Reset) {
            continue;
        }

        ReleaseItem(item);
        if (last != nullptr && last->publisher == item.publisher && last->key == item.key) {
            item.publisher = 0; // 한 필드의 항목은 이어져 있다
            continue;
        }

        item.element = BytecodeElementEvent::Reset;
        item.scalarCount = 0;
        item.refCount = 0;
        last = &item;
    }
}

} // namespace rocks::sparks
