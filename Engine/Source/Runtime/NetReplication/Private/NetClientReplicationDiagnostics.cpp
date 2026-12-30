#include "NetClientWriteGuard.h"
#include "NetReplicationLog.h"

#include <Core/Text/StringBuilder.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetClientReplication.h>

// 받는 쪽의 쓰기 경고와 적용 기록이다(Docs/Design/GameNetworking 6.45·6.46절). 복제의 결과를 바꾸지
// 않는다. 메모리가 없으면 그 기록만 빠진다.
namespace rocks::net {

void NetClientReplication::AttachWriteGuard() noexcept {
    auto made =
        UniquePtr<NetClientWriteGuard>::TryMake(NetAllocator(), *this, *host_, *registry_, access_);
    if (!made) {
        Log::Warning(LogNetRepl,
                     "Writes to received fields are not reported (net.debug.warn_client_write): "
                     "{Error}",
                     ErrorCodeName(made.Error()));
        return;
    }

    if (made.Value()->TryAttach()) {
        writeGuard_ = Move(made.Value());
    }
}

void NetClientReplication::WatchPart(const Slot& slot, const Part& part) noexcept {
    // 딸린 것은 만든 뒤로 이쪽 게임의 것이다.
    const bool companion = slot.origin && slot.origin->Get().companion;
    if (writeGuard_ && !companion && part.made && part.finished) {
        writeGuard_->Watch(store_.Object(part.ref));
    }
}

void NetClientReplication::UnwatchState(NetStateRef ref) noexcept {
    if (writeGuard_ && ref.IsValid()) {
        writeGuard_->Unwatch(store_.Object(ref));
    }
}

void NetClientReplication::UnwatchParts(const Slot& slot) noexcept {
    for (const Part& part : slot.parts) {
        UnwatchState(part.ref);
    }
}

// Registry는 켠 객체가 남아 있으면 sink를 떼지 못하게 한다.
void NetClientReplication::UnwatchAll() noexcept {
    for (usize page = 0; writeGuard_ && page < pages_.Size(); ++page) {
        for (uint32 cell = 0; pages_[page] && cell < PageSlots; ++cell) {
            UnwatchParts(pages_[page]->slots[cell]);
        }
    }
}

NetObjectReference NetClientReplication::FindReference(ObjectHandle object) const noexcept {
    NetObjectReference released;
    for (uint32 page = 0; !object.IsNull() && page < pages_.Size(); ++page) {
        for (uint32 cell = 0; pages_[page] && cell < PageSlots; ++cell) {
            const Slot& slot = pages_[page]->slots[cell];
            for (usize number = 0; number < slot.parts.Size(); ++number) {
                const Part& part = slot.parts[number];
                // 내린 레벨의 번호는 부분의 타입만 남는다.
                const ObjectHandle held = slot.kept            ? part.kept
                                          : part.ref.IsValid() ? store_.Object(part.ref)
                                                               : ObjectHandle{};
                if (held != object) {
                    continue;
                }

                const NetObjectReference found{
                    .object = NetObjectId(page * PageSlots + cell, slot.generation),
                    .part = PartNumber(slot, number)};
                if (!slot.kept) {
                    return found;
                }

                released = found;
            }
        }
    }

    return released;
}

void NetClientReplication::NoteStep(StringView step, NetObjectId id, usize part, StringView detail,
                                    StringView separator) const noexcept {
    if (!logApply_) {
        return;
    }

    char groupText[16];
    char partText[32];
    FixedStringBuilder group{Span<char>(groupText)};
    FixedStringBuilder place{Span<char>(partText)};
    if (stepRevision_ != 0) {
        group.AppendFormat("{}", stepRevision_);
    } else {
        group.Append("pending");
    }

    if (part != WholeObject) {
        place.AppendFormat(" part {}", part);
    }

    Log::Info(LogNetRepl, "apply {Group}: {Step} #{Index}.{Generation}{Part}{Separator}{Detail}",
              group.View(), step, id.Index(), uint32{id.Generation()}, place.View(),
              detail.IsEmpty() ? StringView() : separator, detail);
}

void NetClientReplication::NoteFields(StringView step, NetObjectId id, usize part,
                                      const NetSchema& schema,
                                      const NetFieldMask& fields) const noexcept {
    if (!logApply_ || fields.IsEmpty()) {
        return;
    }

    StringBuilder<256> names(NetAllocator());
    for (usize field = 0; field < schema.Fields().Size(); ++field) {
        if (fields.Test(field)) {
            names.Append(names.View().IsEmpty() ? "" : ", ").Append(schema.Fields()[field].name);
        }
    }

    if (names.Status()) {
        NoteStep(step, id, part, names.View(), ": ");
    }
}

void NetClientReplication::NoteWritten(NetObjectId id, usize part, const NetSchema& schema,
                                       const NetFieldMask& tried,
                                       const NetFieldMask& remaining) const noexcept {
    if (!logApply_) {
        return;
    }

    NetFieldMask refused;
    for (usize field = 0; field < schema.Fields().Size(); ++field) {
        if (tried.Test(field) && !wrote_.Test(field) && !remaining.Test(field)) {
            refused.Set(field);
        }
    }

    NoteFields("wrote", id, part, schema, wrote_);
    NoteFields("could not write", id, part, schema, refused);
    // 되풀이해도 쓰지 못하는 값이 수신 단계마다 한 줄씩 남기지 않게 한다.
    if (stepRevision_ != 0 || !wrote_.IsEmpty() || !refused.IsEmpty()) {
        NoteFields("still has to write", id, part, schema, remaining);
    }
}

} // namespace rocks::net
