#include <NetReplication/NetServerReplication.h>

// 실행 중에 바꾸는 "처음에만 보내는 필드"다(Docs/Design/GameNetworking 6.28절).
namespace rocks::net {

Result<void> NetServerReplication::SetInitialOnlyFields(ObjectHandle object,
                                                        Span<const Guid> fields,
                                                        NetInitialOnlyFor who) noexcept {
    RequireNotSending();
    const NetObjectId id = Find(object);
    Slot* slot = SlotOf(id);
    const NetStateRef ref = capture_.Find(object);
    if (slot == nullptr || !ref.IsValid()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const NetTypeSchema& type = *store_.Type(ref);
    NetFieldMask wanted;
    for (const Guid& field : fields) {
        const uint32 number = type.Type().NetFieldIndex(field);
        if (number == NetFieldIndexNone) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        const NetTypeSchema::FieldRange range = type.SchemaFields(number);
        for (uint32 at = range.first; at < range.first + range.count; ++at) {
            wanted.Set(at);
        }
    }

    if (wanted.IsEmpty() && !HasInitialOnly(*slot, object)) {
        return Result<void>::Success();
    }

    auto entry = InitialOnlyOf(*slot, object);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    entry.Value()->wanted = wanted;
    entry.Value()->wantedWho = who;
    if (!entry.Value()->IsSettled()) {
        QueueSwitch(id.Index(), NetTouch::Group);
    }

    return Result<void>::Success();
}

Result<void> NetServerReplication::ResendInitialFields(ObjectHandle object) noexcept {
    RequireNotSending();
    const NetObjectId id = Find(object);
    Slot* slot = SlotOf(id);
    if (slot == nullptr || !capture_.Find(object).IsValid()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto entry = InitialOnlyOf(*slot, object);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    entry.Value()->resend = true;
    QueueSwitch(id.Index(), NetTouch::Resent);
    return Result<void>::Success();
}

bool NetServerReplication::HasInitialOnly(const Slot& slot, ObjectHandle object) noexcept {
    if (slot.options) {
        for (const InitialOnlyFields& entry : slot.options->initialOnly) {
            if (entry.object == object) {
                return true;
            }
        }
    }

    return false;
}

Result<NetServerReplication::InitialOnlyFields*>
NetServerReplication::InitialOnlyOf(Slot& slot, ObjectHandle object) noexcept {
    using Entry = Result<InitialOnlyFields*>;
    auto options = OptionsOf(slot);
    if (!options) {
        return Entry::Failure(options.Error());
    }

    for (InitialOnlyFields& entry : options.Value()->initialOnly) {
        if (entry.object == object) {
            return Entry::Success(&entry);
        }
    }

    return options.Value()->initialOnly.TryEmplaceBack(InitialOnlyFields{.object = object});
}

bool NetServerReplication::HasResend(const Slot& slot) noexcept {
    if (slot.options) {
        for (const InitialOnlyFields& entry : slot.options->initialOnly) {
            if (entry.resend) {
                return true;
            }
        }
    }

    return false;
}

void NetServerReplication::QueueSwitch(uint32 index, NetTouch why) noexcept {
    NoteTouch(index, why);
    if (!slots_[index].switching) {
        // TakeSlot이 자리 수만큼 잡아 두었다.
        slots_[index].switching = true;
        (void)switching_.TryPushBack(index);
    }
}

// 담기 전에 바꾸면 옛 값이 새 회차에 실려 확인되고, 뒤에 담은 값은 목록이 빼므로 다시 갈 길이 없다.
bool NetServerReplication::TrySwitch(InitialOnlyFields& entry, const NetFieldMask& unread,
                                     const NetFieldMask& always) noexcept {
    bool waiting = false;
    for (usize field = 0; field < NetMaxSchemaFields; ++field) {
        const bool resent = entry.resend && (always.Test(field) || entry.wanted.Test(field));
        const bool changes = entry.fields.Test(field) != entry.wanted.Test(field) ||
                             (entry.fields.Test(field) && entry.who != entry.wantedWho);
        waiting = waiting || ((changes || resent) && unread.Test(field));
    }

    if (waiting || entry.IsSettled()) {
        return false;
    }

    entry.fields = entry.wanted;
    entry.who = entry.wantedWho;
    entry.resend = false;
    return true;
}

void NetServerReplication::DropInitialOnly(Slot& slot, ObjectHandle object) noexcept {
    if (!slot.options) {
        return;
    }

    Array<InitialOnlyFields>& entries = slot.options->initialOnly;
    for (usize at = 0; at < entries.Size(); ++at) {
        if (entries[at].object == object) {
            (void)entries.TryRemoveAtSwap(at);
            return;
        }
    }
}

void NetServerReplication::SwitchInitialOnly() noexcept {
    usize kept = 0;
    for (const uint32 index : switching_) {
        Slot& slot = slots_[index];
        slot.switching = false;
        if (slot.state != SlotState::Live || !slot.options) {
            continue; // 그사이 풀렸다. 다른 객체가 이 자리를 쓰고 있을 수도 있다
        }

        bool switched = false;
        bool isForController = true;
        Array<InitialOnlyFields>& entries = slot.options->initialOnly;
        for (usize at = entries.Size(); at-- != 0;) {
            InitialOnlyFields& entry = entries[at];
            const NetStateRef ref = capture_.Find(entry.object);
            if (ref.IsValid()) {
                const bool isNarrow = entry.IsForController();
                if (TrySwitch(entry, store_.DirtyFields(ref),
                              store_.Type(ref)->Schema().InitialFields())) {
                    switched = true;
                    isForController = isForController && isNarrow;
                }
            }

            if (!entry.IsSettled()) {
                slot.switching = true;
            } else if (entry.fields.IsEmpty()) {
                (void)entries.TryRemoveAtSwap(at);
            }
        }

        if (slot.switching) {
            switching_[kept++] = index;
        }

        if (!switched) {
            continue;
        }

        // 범위 밖(paused)인 것도 넘긴다. 돌아올 때 회차를 넘기지 않는다.
        for (const UniquePtr<Connection>& connection : connections_) {
            if (!connection || (isForController && connection->number != slot.controller)) {
                continue;
            }

            const Record& record = *FindRecord(*connection, index);
            if (record.state == NetRecordState::Creating ||
                record.state == NetRecordState::Present) {
                NextEpoch(RecordOf(*connection, index));
                Refresh(*connection, index);
            }
        }
    }

    // 줄이기는 실패하지 않는다.
    (void)switching_.TryResize(kept);
}

} // namespace rocks::net
