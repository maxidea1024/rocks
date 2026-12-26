#include <NetReplication/NetServerReplication.h>

// 실행 중에 바꾸는 "처음에만 보내는 필드"다(Docs/Design/GameNetworking 6.28절).
namespace rocks::net {

Result<void> NetServerReplication::SetInitialOnlyFields(ObjectHandle object,
                                                        Span<const Guid> fields) noexcept {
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

    InitialOnlyFields* entry = nullptr;
    if (slot->options) {
        for (InitialOnlyFields& known : slot->options->initialOnly) {
            entry = known.object == object ? &known : entry;
        }
    }

    if (entry == nullptr) {
        if (wanted.IsEmpty()) {
            return Result<void>::Success();
        }

        auto options = OptionsOf(*slot);
        if (!options) {
            return Result<void>::Failure(options.Error());
        }

        auto added =
            options.Value()->initialOnly.TryEmplaceBack(InitialOnlyFields{.object = object});
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        entry = added.Value();
    }

    entry->wanted = wanted;
    if (!(entry->fields == wanted)) {
        NoteTouch(id.Index(), NetTouch::Group);
    }

    if (!slot->switching && !(entry->fields == wanted)) {
        // TakeSlot이 자리 수만큼 잡아 두었다.
        slot->switching = true;
        (void)switching_.TryPushBack(id.Index());
    }

    return Result<void>::Success();
}

// 담기 전에 바꾸면 옛 값이 새 회차에 실려 확인되고, 뒤에 담은 값은 목록이 빼므로 다시 갈 길이 없다.
bool NetServerReplication::TrySwitch(InitialOnlyFields& entry,
                                     const NetFieldMask& unread) noexcept {
    bool waiting = false;
    for (usize field = 0; field < NetMaxSchemaFields; ++field) {
        waiting =
            waiting || (entry.fields.Test(field) != entry.wanted.Test(field) && unread.Test(field));
    }

    if (waiting || entry.fields == entry.wanted) {
        return false;
    }

    entry.fields = entry.wanted;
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
        Array<InitialOnlyFields>& entries = slot.options->initialOnly;
        for (usize at = entries.Size(); at-- != 0;) {
            InitialOnlyFields& entry = entries[at];
            const NetStateRef ref = capture_.Find(entry.object);
            if (ref.IsValid()) {
                switched = TrySwitch(entry, store_.DirtyFields(ref)) || switched;
            }

            if (!(entry.fields == entry.wanted)) {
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
            if (!connection) {
                continue;
            }

            Record& record = RecordOf(*connection, index);
            if (record.state == NetRecordState::Creating ||
                record.state == NetRecordState::Present) {
                NextEpoch(record);
                Refresh(*connection, index);
            }
        }
    }

    // 줄이기는 실패하지 않는다.
    (void)switching_.TryResize(kept);
}

} // namespace rocks::net
