#include <Object/FrameEvent.h>

#include <Base/PlacementNew.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>

// 형식 지운 이벤트 상태의 구현이다(Docs/Design/ScriptRuntime/13-EI3c-EI3d.ko.md d2-D3). 바인딩
// 레코드·미해결 레코드·발행 문맥 규칙은 Object/Event.h의 Event<Args...>와 같다(같은 시험 표가 두
// 구현을 돈다 — EventTests).
namespace rocks {

namespace {

using FrameDelegate = Delegate<void(const void*)>;

// 두 배치가 같은 frame을 만드는지다(TakeState — 칸 서술은 digest가 담는다).
bool SameFrameEventLayout(const FrameLayout& left, const FrameLayout& right) noexcept {
    return left.size == right.size && left.alignment == right.alignment &&
           left.count == right.count && left.errorOffset == right.errorOffset &&
           left.digest == right.digest;
}

} // namespace

struct FrameEvent::State {
    struct Record {
        uint64 id;
        FunctionBinding binding;
        DelegateHandle handle;
        bool dead;
    };

    // 발행 하나의 문맥이다(중첩 발행은 outer로 잇는다).
    struct Scope {
        ObjectRegistry* registry;
        const ObjectAccessContext* access;
        ErrorCode firstError;
        Scope* outer;
    };

    struct Unresolved {
        uint64 id;
        ObjectHandle target;
        Guid functionId;
    };

    State(Allocator& allocator, const FrameLayout& frameLayout) noexcept
        : records(allocator), unresolved(allocator), delegate(allocator), layout(&frameLayout) {
    }

    template <class Matches>
    usize EraseUnresolved(Matches&& matches) noexcept {
        usize kept = 0;
        const usize count = unresolved.Size();
        for (usize index = 0; index < count; ++index) {
            if (!matches(unresolved[index])) {
                unresolved[kept++] = unresolved[index];
            }
        }

        // 줄이기는 실패하지 않는다.
        (void)unresolved.TryResize(kept);
        return count - kept;
    }

    Record* Find(uint64 id) noexcept {
        return const_cast<Record*>(static_cast<const State*>(this)->Find(id));
    }

    const Record* Find(uint64 id) const noexcept {
        usize low = 0;
        usize high = records.Size();
        while (low < high) {
            const usize middle = low + (high - low) / 2;
            if (records[middle].id < id) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        return low < records.Size() && records[low].id == id ? &records[low] : nullptr;
    }

    usize LiveRecords() const noexcept {
        usize live = 0;
        for (const Record& record : records) {
            live += record.dead ? 0 : 1;
        }

        return live;
    }

    void Erase(uint64 id) noexcept {
        Record* record = Find(id);
        if (record == nullptr) {
            return;
        }

        if (!records.TryRemoveAt(static_cast<usize>(record - records.Data()))) {
            platform::Fatal("FrameEvent record removal failed");
        }
    }

    // matches가 참인 레코드를 죽음 표시하고 Core 정리를 한 번 부른다(Event::RemoveMatching과 같다).
    template <class Matches>
    usize RemoveMatching(Matches&& matches) noexcept {
        usize removed = 0;
        for (Record& record : records) {
            if (!record.dead && matches(record)) {
                record.dead = true;
                record.handle.Reset();
                ++removed;
            }
        }

        if (removed != 0) {
            delegate.CompactDead();
        }

        return removed;
    }

    // 리플렉션 바인딩의 delegate 항목이다(Event의 BoundTarget과 같다 — 상태와 바인딩 id만 쥔다).
    struct BoundTarget {
        BoundTarget(State* owner, uint64 binding) noexcept : state(owner), id(binding) {
        }

        BoundTarget(BoundTarget&& source) noexcept : state(source.state), id(source.id) {
            source.state = nullptr;
        }

        BoundTarget(const BoundTarget&) = delete;
        BoundTarget& operator=(const BoundTarget&) = delete;
        BoundTarget& operator=(BoundTarget&&) = delete;

        ~BoundTarget() noexcept {
            if (state != nullptr) {
                state->Erase(id);
            }
        }

        bool IsAlive() const noexcept {
            const Record* record = state == nullptr ? nullptr : state->Find(id);
            return record != nullptr && !record->dead;
        }

        void operator()(const void* frame) noexcept {
            Record* record = state->Find(id);
            Scope* scope = state->current;
            if (record == nullptr || record->dead || scope == nullptr) {
                return;
            }

            // binding을 복사해 부른다(호출된 함수가 같은 이벤트에 TryBind하면 레코드 배열이
            // 옮겨진다). 호출은 frame을 바꾸지 않는다(FunctionBinding::Invoke 계약).
            const FunctionBinding binding = record->binding;
            auto called = binding.InvokeWithDigest(*scope->registry, *scope->access,
                                                   const_cast<void*>(frame), state->layout->digest);
            if (called) {
                return;
            }

            if (scope->firstError == ErrorCode::None) {
                scope->firstError = called.Error();
            }

            if (called.Error() == ErrorCode::StaleHandle ||
                called.Error() == ErrorCode::Destroyed) {
                if (Record* again = state->Find(id)) {
                    again->dead = true;
                    again->handle.Reset();
                }
            }
        }

        State* state;
        uint64 id;
    };

    // native 구독의 delegate 항목이다(EventOps의 SubscriberTarget과 같다 — 소멸이 release를 한 번
    // 부른다). 발행 frame을 그대로 넘긴다.
    struct SubscriberTarget {
        explicit SubscriberTarget(const EventSubscriber& value) noexcept : subscriber(value) {
        }

        SubscriberTarget(SubscriberTarget&& source) noexcept : subscriber(source.subscriber) {
            source.subscriber.ops = nullptr;
        }

        SubscriberTarget(const SubscriberTarget&) = delete;
        SubscriberTarget& operator=(const SubscriberTarget&) = delete;
        SubscriberTarget& operator=(SubscriberTarget&&) = delete;

        ~SubscriberTarget() noexcept {
            if (subscriber.ops != nullptr) {
                subscriber.ops->release(subscriber.state, subscriber.key);
            }
        }

        bool IsAlive() const noexcept {
            return subscriber.ops != nullptr &&
                   subscriber.ops->alive(subscriber.state, subscriber.key);
        }

        void operator()(const void* frame) noexcept {
            subscriber.ops->deliver(subscriber.state, subscriber.key, frame, ErrorCode::None);
        }

        EventSubscriber subscriber;
    };

    // 바인딩 id 순이다. delegate보다 먼저 선언해 나중에 소멸한다(delegate 항목의 소멸이 레코드를
    // 지운다).
    Array<Record> records;
    Array<Unresolved> unresolved;
    MulticastDelegate<void(const void*)> delegate;
    const FrameLayout* layout;
    uint64 nextId = 1;
    usize liveAtLastCompact = 0;
    Scope* current = nullptr;
};

FrameEvent::FrameEvent(Allocator& allocator, const FrameLayout& layout) noexcept
    : allocator_(&allocator), layout_(&layout) {
}

FrameEvent::~FrameEvent() noexcept {
    if (state_ != nullptr) {
        DestroyAt(state_);
        if (!allocator_->Deallocate(state_)) {
            platform::Fatal("FrameEvent state release failed");
        }
    }
}

Result<void> FrameEvent::EnsureState() noexcept {
    if (state_ != nullptr) {
        return Result<void>::Success();
    }

    auto memory = allocator_->Allocate(sizeof(State), alignof(State));
    if (!memory) {
        return Result<void>::Failure(memory.Error());
    }

    state_ = InitializeAt<State>(memory.Value(), *allocator_, *layout_);
    return Result<void>::Success();
}

Result<DelegateHandle> FrameEvent::TrySubscribe(EventSubscriber subscriber) noexcept {
    if (subscriber.ops == nullptr || subscriber.ops->alive == nullptr ||
        subscriber.ops->deliver == nullptr || subscriber.ops->release == nullptr) {
        return Result<DelegateHandle>::Failure(ErrorCode::InvalidArgument);
    }

    // 여기부터 target이 release를 맡는다(상태 할당 실패면 target의 소멸, TryAdd 실패면 남은
    // delegate의 소멸이 한 번 부른다).
    State::SubscriberTarget target(subscriber);
    if (auto ensured = EnsureState(); !ensured) {
        return Result<DelegateHandle>::Failure(ensured.Error());
    }

    return state_->delegate.TryAdd(FrameDelegate::CreateLambda(Move(target)));
}

Result<DelegateHandle> FrameEvent::TryBind(ObjectRegistry& registry,
                                           const ObjectAccessContext& access, ObjectHandle target,
                                           Guid functionId) noexcept {
    if (auto ensured = EnsureState(); !ensured) {
        return Result<DelegateHandle>::Failure(ensured.Error());
    }

    State& state = *state_;
    if (state.records.Size() >= state.liveAtLastCompact * 2 + MulticastCompactSlack) {
        Compact(registry, access);
    }

    for (const State::Record& record : state.records) {
        if (!record.dead && record.binding.Target() == target &&
            record.binding.FunctionId() == functionId) {
            return Result<DelegateHandle>::Failure(ErrorCode::AlreadyExists);
        }
    }

    auto binding =
        FunctionBinding::CreateWithLayout(registry, access, target, functionId, *layout_);
    if (!binding) {
        return Result<DelegateHandle>::Failure(binding.Error());
    }

    if (auto reserved = state.records.TryEnsureCapacity(state.records.Size() + 1); !reserved) {
        return Result<DelegateHandle>::Failure(reserved.Error());
    }

    const uint64 id = state.nextId++;
    if (!state.records.TryPushBack(State::Record{id, binding.Value(), DelegateHandle{}, false})) {
        platform::Fatal("FrameEvent reserved record push failed");
    }

    // 실패하면 항목의 소멸이 레코드를 지운다(BoundTarget 소멸자).
    auto added = state.delegate.TryAdd(FrameDelegate::CreateLambda(State::BoundTarget(state_, id)));
    if (!added) {
        return added;
    }

    if (State::Record* record = state.Find(id)) {
        record->handle = added.Value();
    }

    // 같은 쌍의 미해결 레코드는 이제 풀렸다(ED24).
    state.EraseUnresolved([&](const State::Unresolved& kept) noexcept {
        return kept.target == target && kept.functionId == functionId;
    });
    return added;
}

Result<void> FrameEvent::TryKeepUnresolved(ObjectHandle target, Guid functionId) noexcept {
    if (target.IsNull() || functionId == Guid{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto ensured = EnsureState(); !ensured) {
        return ensured;
    }

    for (const State::Record& record : state_->records) {
        if (!record.dead && record.binding.Target() == target &&
            record.binding.FunctionId() == functionId) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    for (const State::Unresolved& kept : state_->unresolved) {
        if (kept.target == target && kept.functionId == functionId) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    if (auto pushed =
            state_->unresolved.TryPushBack(State::Unresolved{state_->nextId, target, functionId});
        !pushed) {
        return pushed;
    }

    ++state_->nextId;
    return Result<void>::Success();
}

usize FrameEvent::UnresolvedCount() const noexcept {
    return state_ == nullptr ? 0 : state_->unresolved.Size();
}

bool FrameEvent::Remove(DelegateHandle handle) noexcept {
    if (state_ == nullptr || !handle.IsValid()) {
        return false;
    }

    for (State::Record& record : state_->records) {
        if (record.handle == handle) {
            record.dead = true;
            record.handle.Reset();
            break;
        }
    }

    return state_->delegate.Remove(handle);
}

bool FrameEvent::Unbind(DelegateHandle handle) noexcept {
    if (state_ == nullptr || !handle.IsValid()) {
        return false;
    }

    return state_->RemoveMatching(
               [&](const State::Record& record) noexcept { return record.handle == handle; }) != 0;
}

bool FrameEvent::Unbind(ObjectHandle target, Guid functionId) noexcept {
    if (state_ == nullptr) {
        return false;
    }

    const usize kept = state_->EraseUnresolved([&](const State::Unresolved& entry) noexcept {
        return entry.target == target && entry.functionId == functionId;
    });
    return state_->RemoveMatching([&](const State::Record& record) noexcept {
        return record.binding.Target() == target && record.binding.FunctionId() == functionId;
    }) + kept !=
           0;
}

usize FrameEvent::UnbindAll(ObjectHandle target) noexcept {
    if (state_ == nullptr) {
        return 0;
    }

    const usize removed = state_->RemoveMatching(
        [&](const State::Record& record) noexcept { return record.binding.Target() == target; });
    state_->liveAtLastCompact = state_->LiveRecords();
    return removed + state_->EraseUnresolved([&](const State::Unresolved& entry) noexcept {
        return entry.target == target;
    });
}

void FrameEvent::Clear() noexcept {
    if (state_ == nullptr) {
        return;
    }

    for (State::Record& record : state_->records) {
        record.dead = true;
        record.handle.Reset();
    }

    state_->delegate.Clear();
    state_->liveAtLastCompact = 0;
    state_->unresolved.Clear();
}

usize FrameEvent::Compact(ObjectRegistry& registry, const ObjectAccessContext& access) noexcept {
    if (state_ == nullptr) {
        return 0;
    }

    auto gone = [&](ObjectHandle target) noexcept {
        auto lifecycle = registry.InspectLifecycle(access, target);
        return lifecycle ? lifecycle.Value() != ObjectLifecycle::Alive
                         : lifecycle.Error() == ErrorCode::StaleHandle;
    };
    const usize removed = state_->RemoveMatching(
        [&](const State::Record& record) noexcept { return gone(record.binding.Target()); });
    state_->liveAtLastCompact = state_->LiveRecords();
    return removed + state_->EraseUnresolved([&](const State::Unresolved& entry) noexcept {
        return gone(entry.target);
    });
}

Result<void> FrameEvent::ForEachBinding(EventBindingVisitor visitor, void* user) const noexcept {
    if (visitor == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (state_ == nullptr) {
        return Result<void>::Success();
    }

    // 두 목록 모두 번호 오름차순이다 — 병합한다.
    const Array<State::Record>& records = state_->records;
    const Array<State::Unresolved>& unresolved = state_->unresolved;
    usize next = 0;
    usize nextUnresolved = 0;
    while (next < records.Size() || nextUnresolved < unresolved.Size()) {
        const bool takeRecord =
            nextUnresolved == unresolved.Size() ||
            (next < records.Size() && records[next].id < unresolved[nextUnresolved].id);
        if (takeRecord) {
            const State::Record& record = records[next++];
            if (record.dead) {
                continue;
            }

            if (auto visited =
                    visitor(user, record.binding.Target(), record.binding.FunctionId(), true);
                !visited) {
                return visited;
            }

            continue;
        }

        const State::Unresolved& kept = unresolved[nextUnresolved++];
        if (auto visited = visitor(user, kept.target, kept.functionId, false); !visited) {
            return visited;
        }
    }

    return Result<void>::Success();
}

bool FrameEvent::IsBound() const noexcept {
    return state_ != nullptr && state_->delegate.IsBound();
}

usize FrameEvent::BindingCount() const noexcept {
    return state_ == nullptr ? 0 : state_->records.Size();
}

Result<void> FrameEvent::TakeState(FrameEvent& source) noexcept {
    if (source.state_ == nullptr) {
        return Result<void>::Success();
    }

    if (state_ != nullptr || allocator_ != source.allocator_ ||
        !SameFrameEventLayout(*layout_, *source.layout_)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (source.state_->current != nullptr) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // delegate 항목은 상태 주소를 쥐므로 상태 자체는 옮기지 않고 소유만 넘긴다.
    state_ = source.state_;
    source.state_ = nullptr;
    state_->layout = layout_;
    return Result<void>::Success();
}

Result<void> FrameEvent::TryBroadcast(const EventContext& context, const void* frame) noexcept {
    if (frame == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (state_ == nullptr) {
        return Result<void>::Success();
    }

    auto pinned = context.registry.TryPin<Object>(context.access, context.publisher);
    if (!pinned) {
        return Result<void>::Failure(pinned.Error());
    }

    State::Scope scope{&context.registry, &context.access, ErrorCode::None, state_->current};
    state_->current = &scope;
    state_->delegate.Broadcast(frame);
    state_->current = scope.outer;
    return scope.firstError == ErrorCode::None ? Result<void>::Success()
                                               : Result<void>::Failure(scope.firstError);
}

} // namespace rocks
