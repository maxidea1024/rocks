#include "ScriptEventLinks.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <ScriptRuntime/ScriptRuntime.h>

// 엔진 Event의 session 구독 표다(Docs/Design/ScriptRuntime/13-EI3c-EI3d.ko.md d1-D4·d1-D5).

namespace rocks::detail {

namespace {

constexpr LogCategory LogScriptEventLinks{"ScriptRuntime"};

// 끊기의 정상 실패다(발행자가 이미 갔거나 항목이 이미 지워졌다).
bool AlreadyGone(ErrorCode error) noexcept {
    return error == ErrorCode::StaleHandle || error == ErrorCode::Destroyed ||
           error == ErrorCode::NotFound;
}

// 수리 대기로 받는 구독 실패다(발행자를 누가 빌림, 발행자가 죽음 — 다음 경계가 정리한다).
bool RepairableSubscribeError(ErrorCode error) noexcept {
    return error == ErrorCode::Busy || error == ErrorCode::StaleHandle ||
           error == ErrorCode::Destroyed;
}

} // namespace

ScriptEventLinks::ScriptEventLinks(Allocator& allocator, ScriptRuntime& owner) noexcept
    : allocator_(&allocator), owner_(&owner), slots_(allocator), heads_(allocator),
      scalars_(allocator), refs_(allocator), buffers_(allocator), lost_(allocator) {
}

Result<ScriptEventLinks*> ScriptEventLinks::Create(Allocator& allocator,
                                                   ScriptRuntime& owner) noexcept {
    auto storage = allocator.Allocate(sizeof(ScriptEventLinks), alignof(ScriptEventLinks));
    if (!storage) {
        return Result<ScriptEventLinks*>::Failure(storage.Error());
    }

    return Result<ScriptEventLinks*>::Success(
        InitializeAt<ScriptEventLinks>(storage.Value(), allocator, owner));
}

void ScriptEventLinks::Destroy(ScriptEventLinks* links) noexcept {
    Allocator& allocator = *links->allocator_;
    links->~ScriptEventLinks();
    static_cast<void>(allocator.Deallocate(links));
}

void ScriptEventLinks::Close() noexcept {
    ScriptHost& host = owner_->Host();
    for (uint32 index = 0; index < slots_.Size(); ++index) {
        if (slots_[index].state != SlotState::Subscribed) {
            continue;
        }

        // generation을 먼저 올린다: unsubscribe 안의 release가 이 칸을 수리로 바꾸지 않는다.
        ++slots_[index].generation;
        const ScriptHost::EventBinding* event = host.EventBindingOf(slots_[index].binding);
        auto removed =
            event->ops->unsubscribe(*event->ops, host.Registry(), host.Access(),
                                    host.FromVm(slots_[index].publisher), slots_[index].handle);
        if (!removed && !AlreadyGone(removed.Error())) {
            Log::Warning(LogScriptEventLinks,
                         "Sparks event subscription to '{Event}' could not be removed while the "
                         "runtime closes ({Error}); the publisher's next cleanup removes it",
                         event->name.View(), ErrorCodeName(removed.Error()));
        }
    }

    owner_ = nullptr;
    if (outstanding_ == 0) {
        Destroy(this);
    }
}

uint32 ScriptEventLinks::Match(uint64 key) const noexcept {
    const auto index = static_cast<uint32>(key >> 32);
    const auto generation = static_cast<uint32>(key);
    return index < slots_.Size() && slots_[index].generation == generation &&
                   slots_[index].state == SlotState::Subscribed
               ? index
               : NoSlot;
}

uint32 ScriptEventLinks::FindSlot(uint64 publisher, uint64 binding) const noexcept {
    const uint32* head = heads_.Find(publisher);
    for (uint32 index = head == nullptr ? NoSlot : *head; index != NoSlot;
         index = slots_[index].next) {
        if (slots_[index].binding == binding) {
            return index;
        }
    }

    return NoSlot;
}

void ScriptEventLinks::Unlink(uint32 index) noexcept {
    uint32* head = heads_.Find(slots_[index].publisher);
    if (head == nullptr) {
        return;
    }

    if (*head == index) {
        if (slots_[index].next == NoSlot) {
            static_cast<void>(heads_.Erase(slots_[index].publisher));
        } else {
            *head = slots_[index].next;
        }

        return;
    }

    for (uint32 at = *head; at != NoSlot; at = slots_[at].next) {
        if (slots_[at].next == index) {
            slots_[at].next = slots_[index].next;
            return;
        }
    }
}

void ScriptEventLinks::FreeSlot(uint32 index) noexcept {
    SetState(index, SlotState::Free);
    Slot& slot = slots_[index];
    ++slot.generation; // 이 칸을 가리키던 엔진 항목은 이제 죽었다(alive 거짓)
    slot.connections = 0;
    slot.handle.Reset();
    slot.next = freeHead_;
    freeHead_ = index;
    --liveSlots_;
}

void ScriptEventLinks::SetState(uint32 index, SlotState next) noexcept {
    SlotState& state = slots_[index].state;
    repairCount_ -= state == SlotState::Repair ? 1 : 0;
    repairCount_ += next == SlotState::Repair ? 1 : 0;
    state = next;
}

ErrorCode ScriptEventLinks::Subscribe(uint32 index) noexcept {
    ScriptHost& host = owner_->Host();
    const uint64 publisher = slots_[index].publisher;
    const ScriptHost::EventBinding* event = host.EventBindingOf(slots_[index].binding);
    // 넘기기 전에 센다: 실패면 subscribe가 돌아오기 전에 release가 내린다(d1-D1 release 계약).
    // subscribe 동안은 Pending이다(alive 참 — 수리에서 다시 구독할 때도).
    ++outstanding_;
    const SlotState before = slots_[index].state;
    SetState(index, SlotState::Pending);
    static constexpr EventSubscriberOps Ops{&ScriptEventLinks::AliveThunk,
                                            &ScriptEventLinks::DeliverThunk,
                                            &ScriptEventLinks::ReleaseThunk};
    const EventSubscriber subscriber{&Ops, this, KeyOf(index, slots_[index].generation)};
    auto subscribed = event->ops->subscribe(*event->ops, host.Registry(), host.Access(),
                                            host.FromVm(publisher), subscriber);
    if (subscribed) {
        slots_[index].handle = subscribed.Value();
        SetState(index, SlotState::Subscribed);
        return ErrorCode::None;
    }

    const ErrorCode error = subscribed.Error();
    if (error == ErrorCode::OutOfMemory) {
        SetState(index, before);
        return error;
    }

    if (RepairableSubscribeError(error)) {
        SetState(index, SlotState::Repair);
        return error;
    }

    // 계약 위반(WrongThread·WrongContext·ShuttingDown 등): 다시 시도하지 않는다(연결은 남는다).
    Log::Error(LogScriptEventLinks,
               "Sparks could not subscribe to the engine event '{Event}' ({Error}); its Sparks "
               "handlers on this publisher do not run",
               event->name.View(), ErrorCodeName(error));
    SetState(index, SlotState::None);
    return error;
}

Result<void> ScriptEventLinks::Connected(uint64 publisher, uint64 binding) noexcept {
    if (const uint32 found = FindSlot(publisher, binding); found != NoSlot) {
        ++slots_[found].connections; // 수리 대기면 그대로 수리 대기다(d1-D4)
        return Result<void>::Success();
    }

    if (owner_->Host().EventBindingOf(binding) == nullptr) {
        Log::Error(LogScriptEventLinks,
                   "Sparks event connection notice names binding {Binding}, which is not an "
                   "engine event binding",
                   binding);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 칸을 먼저 잡는다: subscribe 안에서 재진입한 release가 칸 배열을 읽는 동안 늘리지 않는다.
    uint32 index = freeHead_;
    if (index == NoSlot) {
        if (auto pushed = slots_.TryPushBack(Slot{}); !pushed) {
            return Result<void>::Failure(pushed.Error());
        }

        index = static_cast<uint32>(slots_.Size() - 1);
    } else {
        freeHead_ = slots_[index].next;
    }

    ++liveSlots_;
    Slot& slot = slots_[index];
    slot.publisher = publisher;
    slot.binding = binding;
    slot.connections = 1;
    slot.next = NoSlot;
    slot.state = SlotState::Pending;
    if (uint32* head = heads_.Find(publisher); head != nullptr) {
        slot.next = *head;
        *head = index;
    } else if (auto inserted = heads_.Insert(publisher, index); !inserted) {
        FreeSlot(index);
        return Result<void>::Failure(inserted.Error());
    }

    if (Subscribe(index) == ErrorCode::OutOfMemory) {
        Unlink(index);
        FreeSlot(index);
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

void ScriptEventLinks::Disconnected(uint64 publisher, uint64 binding) noexcept {
    const uint32 index = FindSlot(publisher, binding);
    if (index == NoSlot) {
        Log::Error(LogScriptEventLinks,
                   "Sparks event disconnection notice for binding {Binding} has no matching "
                   "connection",
                   binding);
        return;
    }

    if (--slots_[index].connections != 0) {
        return;
    }

    const bool subscribed = slots_[index].state == SlotState::Subscribed;
    const DelegateHandle handle = slots_[index].handle;
    // 칸을 먼저 비운다(generation이 올라 그 순간부터 alive 거짓 — unsubscribe 안의 release는 이
    // 칸을 보지 않는다).
    Unlink(index);
    FreeSlot(index);
    if (!subscribed) {
        return;
    }

    ScriptHost& host = owner_->Host();
    const ScriptHost::EventBinding* event = host.EventBindingOf(binding);
    auto removed = event->ops->unsubscribe(*event->ops, host.Registry(), host.Access(),
                                           host.FromVm(publisher), handle);
    if (!removed && !AlreadyGone(removed.Error())) {
        Log::Warning(LogScriptEventLinks,
                     "Sparks event subscription to '{Event}' could not be removed ({Error}); the "
                     "dead entry is removed at the publisher's next cleanup",
                     event->name.View(), ErrorCodeName(removed.Error()));
    }
}

void ScriptEventLinks::BeginStage() noexcept {
    warnedInStage_ = false;
    Repair(false);
}

void ScriptEventLinks::EndEntry() noexcept {
    Repair(true);
    // VM이 상한·할당 실패로 버린 native 항목(inbox 옮기기 포함)도 단계마다 한 번 알린다.
    const uint64 vmDropped = owner_->Session().DroppedNativeEvents();
    if (vmDropped != vmDroppedSeen_) {
        vmDroppedSeen_ = vmDropped;
        NoteDrop("the VM native event limit or an allocation failure", ErrorCode::CapacityExceeded,
                 false);
    }
}

void ScriptEventLinks::Repair(bool dropLost) noexcept {
    if (repairCount_ == 0) {
        return;
    }

    ScriptHost& host = owner_->Host();
    lost_.Clear();
    for (uint32 index = 0; index < slots_.Size(); ++index) {
        if (slots_[index].state != SlotState::Repair) {
            continue;
        }

        const uint64 publisher = slots_[index].publisher;
        if (host.IsAlive(publisher) && !host.IsPendingDestroy(publisher)) {
            const ErrorCode error = Subscribe(index);
            // 구독됨·없음(계약 위반)은 끝, Busy·할당 실패는 다음 경계에 다시 한다.
            if (slots_[index].state != SlotState::Repair || error == ErrorCode::Busy ||
                error == ErrorCode::OutOfMemory) {
                continue;
            }
        }

        // 죽었거나 파괴 대기다: 진입의 전달이 끝난 뒤에만, 그 발행자의 native 항목이 모두 전달된
        // 뒤에 연결을 지운다(이월 마지막 항목 먼저 — 단계가 아닌 진입의 끝에서도, 리뷰 M1).
        if (dropLost && owner_->Session().HasNativeItems(publisher)) {
            continue;
        }

        if (dropLost && !lost_.TryPushBack(LostLink{publisher, slots_[index].binding})) {
            break; // 할당 실패 — 남은 칸은 다음 경계가 지운다
        }
    }

    sparks::VmSession& session = owner_->Session();
    for (const LostLink& link : lost_) {
        // 연결을 지우며 통지한다(Disconnected가 칸을 비운다).
        if (auto removed = session.DisconnectPublisher(link.publisher, link.binding); !removed) {
            Log::Warning(LogScriptEventLinks,
                         "Sparks connections to a destroyed event publisher could not be removed "
                         "({Error}); the next script entry retries",
                         ErrorCodeName(removed.Error()));
        }
    }

    lost_.Clear();
}

bool ScriptEventLinks::AliveThunk(const void* state, uint64 key) noexcept {
    // subscribe 안(Pending)도 산 것이다 — TryAdd가 넣기 전에 죽은 대상을 거부한다.
    const auto* links = static_cast<const ScriptEventLinks*>(state);
    const auto index = static_cast<uint32>(key >> 32);
    return links->owner_ != nullptr && index < links->slots_.Size() &&
           links->slots_[index].generation == static_cast<uint32>(key) &&
           (links->slots_[index].state == SlotState::Subscribed ||
            links->slots_[index].state == SlotState::Pending);
}

void ScriptEventLinks::DeliverThunk(void* state, uint64 key, const void* frame,
                                    ErrorCode error) noexcept {
    static_cast<ScriptEventLinks*>(state)->Deliver(key, frame, error);
}

void ScriptEventLinks::ReleaseThunk(void* state, uint64 key) noexcept {
    auto* links = static_cast<ScriptEventLinks*>(state);
    --links->outstanding_;
    if (links->owner_ == nullptr) {
        if (links->outstanding_ == 0) {
            Destroy(links); // 닫힌 뒤 마지막 항목
        }

        return;
    }

    // 구독 중인 칸의 항목이 엔진 쪽에서 지워졌다(발행자 Clear·논리 파괴·회수): 수리 대기로 둔다.
    // 표 HashMap·VM은 만지지 않는다(Remove·정리 안의 재진입이다).
    if (const uint32 index = links->Match(key); index != NoSlot) {
        links->SetState(index, SlotState::Repair);
        links->slots_[index].handle.Reset();
    }
}

void ScriptEventLinks::Deliver(uint64 key, const void* frame, ErrorCode error) noexcept {
    const uint32 index = owner_ == nullptr ? NoSlot : Match(key);
    if (index == NoSlot) {
        return;
    }

    if (error != ErrorCode::None) {
        NoteDrop("the event arguments could not be copied", error);
        return;
    }

    ScriptHost& host = owner_->Host();
    sparks::VmSession& session = owner_->Session();
    const uint64 publisher = slots_[index].publisher;
    const ScriptHost::EventBinding* event = host.EventBindingOf(slots_[index].binding);
    scalars_.Clear();
    refs_.Clear();
    buffers_.Clear();
    Result<void> posted =
        host.EventArgumentsToVm(*event, frame, session.Execution(), scalars_, refs_, buffers_);
    if (posted) {
        // 항목이 버퍼 참조를 더한다 — 아래에서 이 쪽 참조를 놓는다.
        posted = session.PostNative(publisher, ScriptHost::EventKeyOf(*event), scalars_.View(),
                                    refs_.View(), buffers_.View());
        if (!posted) {
            // VM이 센다(DroppedNativeEvents) — 여기서는 알리기만 한다.
            NoteDrop("the VM did not accept the event", posted.Error(), false);
        }
    } else {
        NoteDrop("the event arguments could not be converted", posted.Error());
    }

    for (sparks::VmBuffer* buffer : buffers_) {
        session.Execution().Release(buffer);
    }

    buffers_.Clear();
}

void ScriptEventLinks::NoteDrop(const char* what, ErrorCode error, bool count) noexcept {
    droppedDeliveries_ += count ? 1 : 0;
    if (warnedInStage_) {
        return;
    }

    warnedInStage_ = true;
    Log::Warning(LogScriptEventLinks,
                 "A native engine event for Sparks handlers was dropped: {What} ({Error}); "
                 "{Count} dropped so far, further drops in this script stage are not logged",
                 what, ErrorCodeName(error),
                 droppedDeliveries_ + owner_->Session().DroppedNativeEvents());
}

} // namespace rocks::detail
