#include "NetStateWriter.h"

#include <NetReplication/NetRpcOutbox.h>
#include <NetReplication/NetServerReplication.h>
#include <NetReplication/NetStateNotes.h>
#include <NetTransport/NetPacketWriter.h>

// NetServerReplication이 캡처에 남기는 쪽지다(Docs/Design/GameNetworking 7.65절).
namespace rocks::net {

NetStateNote NetServerReplication::NoteOf(const Connection& connection, const Written& written,
                                          usize contentStart) const noexcept {
    const Slot& slot = slots_[written.index];
    const NetRecordState state = FindRecord(connection, written.index)->state;
    NetStateNote note;
    note.start = static_cast<uint32>(written.start - contentStart);
    note.bits = written.bits;
    note.object = NetObjectId(written.index, slot.generation);
    // 등록을 푼 객체의 파괴에는 부분이 남아 있지 않다.
    note.schema = slot.parts.IsEmpty() ? NetStateNote::Unknown : slot.parts[0].schema;
    note.action = state == NetRecordState::Destroying ? NetNotedAction::Destroy
                  : state == NetRecordState::Creating ? NetNotedAction::Create
                                                      : NetNotedAction::Update;
    note.isController = state != NetRecordState::Destroying && slot.controller == connection.number;
    return note;
}

void NetServerReplication::NoteContents(const NetStateWriter& writer, const Connection& connection,
                                        const Written& written, usize contentStart,
                                        const Written& before,
                                        NetStateNoteWriter& notes) const noexcept {
    const NetTrafficLog& log = connection.traffic;
    const usize first =
        before.fieldsEnd > log.FirstOpenField() ? before.fieldsEnd : log.FirstOpenField();
    uint32 part = NetStateNote::Unknown;
    for (const NetTrafficLog::Field& field : log.Fields(first, written.fieldsEnd)) {
        if (field.part != part) {
            part = field.part;
            notes.AddPart(part, field.schema);
        }

        notes.AddField(field.field, static_cast<uint32>(field.start - contentStart), field.bits);
    }

    rpcs_->NoteWritten(
        writer.calls.View().Slice(before.callsEnd, written.callsEnd - before.callsEnd),
        contentStart, notes);
    if (FindRecord(connection, written.index)->state == NetRecordState::Destroying) {
        rpcs_->NoteSealed(connection.number, written.index, connection.streams[written.index],
                          usize{written.start} + written.bits, contentStart, notes);
    }
}

void NetServerReplication::NoteFrame(NetStateWriter& writer, const Connection& connection,
                                     usize contentStart, NetPacketWriter& packet) const noexcept {
    writer.notes.Clear();
    NetStateNoteWriter notes(writer.notes);
    Written before;
    for (const Written& written : writer.records) {
        notes.AddRecord(NoteOf(connection, written, contentStart));
        NoteContents(writer, connection, written, contentStart, before, notes);
        before = written;
    }

    if (notes.HasFailed() || connection.traffic.IsNoteLost()) {
        packet.CutNotes();
        return;
    }

    packet.AddNote(writer.notes.View());
}

} // namespace rocks::net
