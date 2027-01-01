#include "NetReportNotes.h"

#include <Core/Algorithms.h>
#include <NetBase/NetMemory.h>
#include <NetTransport/NetMessageHead.h>
#include <NetTransport/NetReliableChannel.h>

namespace rocks::net {
namespace {

constexpr StringView UnknownName = "(unknown)";
constexpr StringView EmptySequenceName = "(empty sequence)";

// 객체의 수를 읽는다. 없거나 수가 아니면 거짓이다.
bool ReadCount(JsonValue object, StringView key, uint64& value) noexcept {
    const JsonValue found = object.Find(key);
    if (!found.IsValid() || !found.IsNumber()) {
        return false;
    }

    auto read = found.TryGetUInt64();
    value = read ? read.Value() : 0;
    return read.IsOk();
}

bool ReadName(JsonValue object, StringView key, StringView& value) noexcept {
    const JsonValue found = object.Find(key);
    if (!found.IsValid() || !found.IsString()) {
        return false;
    }

    value = found.GetString();
    return true;
}

// JSON의 이름과 칸이다. 쓰기와 읽기가 함께 쓴다.
struct CountColumn {
    StringView key;
    uint64 NetReportNoteTotals::* value;
};

struct TypeColumn {
    StringView key;
    uint64 NetReportType::* value;
};

constexpr CountColumn TotalColumns[] = {
    {"sentPackets", &NetReportNoteTotals::sentPackets},
    {"notedPackets", &NetReportNoteTotals::notedPackets},
    {"cutPackets", &NetReportNoteTotals::cutPackets},
    {"guardedPackets", &NetReportNoteTotals::guardedPackets},
    {"unreadableNotes", &NetReportNoteTotals::unreadableNotes},
    {"unreadableNames", &NetReportNoteTotals::unreadableNames},
    {"stateBytes", &NetReportNoteTotals::stateBytes},
    {"explainedStateBytes", &NetReportNoteTotals::explainedStateBytes},
    {"messageBytes", &NetReportNoteTotals::messageBytes},
    {"explainedMessageBytes", &NetReportNoteTotals::explainedMessageBytes},
    {"resentMessageBytes", &NetReportNoteTotals::resentMessageBytes},
    {"connections", &NetReportNoteTotals::connections},
};

constexpr TypeColumn TypeColumns[] = {
    {"records", &NetReportType::records},     {"creates", &NetReportType::creates},
    {"destroys", &NetReportType::destroys},   {"bits", &NetReportType::bits},
    {"fieldBits", &NetReportType::fieldBits}, {"rpcBits", &NetReportType::rpcBits},
    {"headBits", &NetReportType::headBits},   {"resentBits", &NetReportType::resentBits},
};

} // namespace

bool NetReportFrames::Next() noexcept {
    hasNote = false;
    isNoteBad = false;
    note = {};
    message = {};
    fragment = 0;
    fragmentCount = 1;
    content = {};
    contentBits = 0;
    if (!frames_.Next(frame)) {
        for (; hasPending_; Advance()) {
            ++strayNotes;
        }

        return false;
    }

    for (; hasPending_ && pendingOffset_ < frame.byteOffset; Advance()) {
        ++strayNotes;
    }

    if (hasPending_ && pendingOffset_ == frame.byteOffset) {
        hasNote = true;
        note = pending_;
        Advance();
    }

    content = frame.content;
    contentBits = content.Size() * NetBitsPerByte;
    if (!IsMessage()) {
        // 캡처는 다른 frame에 쪽지를 적지 않는다.
        isNoteBad = hasNote && frame.kind != NetFrameKind::State && frame.kind != NetFrameKind::Rpc;
        hasNote = hasNote && !isNoteBad;
        return true;
    }

    NetBitReader bits(frame.content);
    NetMessageHead head;
    if (!head.Read(bits)) {
        isNoteBad = hasNote;
        hasNote = false;
        return true;
    }

    fragment = head.fragment;
    fragmentCount = head.fragmentCount;
    const usize rest = bits.RemainingBits() / NetBitsPerByte;
    content = frame.content.Slice(frame.content.Size() - rest, rest);
    isNoteBad = hasNote && (!message.Read(note) || message.byteCount > NetMaxReliableMessageBytes);
    hasNote = hasNote && !isNoteBad;
    contentBits = hasNote ? usize{message.byteCount} * NetBitsPerByte : rest * NetBitsPerByte;
    return true;
}

StringView NetReportTypeName(const NetSchemaNames* names, uint32 schema) noexcept {
    const NetNamedType* type = names == nullptr ? nullptr : names->TypeAt(schema);
    return type == nullptr ? UnknownName : type->name;
}

StringView NetReportMemberName(const NetSchemaNames* names, const NetStateNote& item) noexcept {
    if (item.isEmpty) {
        return EmptySequenceName;
    }

    const NetNamedType* type = names == nullptr ? nullptr : names->TypeAt(item.schema);
    if (type == nullptr) {
        return UnknownName;
    }

    if (item.kind == NetNoteKind::Rpc) {
        return item.number < type->rpcs.Size() ? type->rpcs[item.number] : UnknownName;
    }

    return item.number < type->fields.Size() ? type->fields[item.number].name : UnknownName;
}

NetReportNotes::NetReportNotes() noexcept
    : types(NetAllocator()), members(NetAllocator()), typeRows_(NetAllocator()),
      memberRows_(NetAllocator()), seen_(NetAllocator()), periods_(NetAllocator()),
      periodRows_(NetAllocator()) {
}

Result<void> NetReportNotes::TryCollect(const NetReportModel& model) noexcept {
    for (const NetCapturedPacket& packet : model.packets) {
        AddPacket(model, packet);
    }

    uint64 totalNs = 0;
    for (const Period& period : periods_) {
        totalNs += period.lastNs - period.firstNs;
    }

    totals.unreadableNames = model.unreadableNames;
    totals.connections = periods_.Size();
    totals.connectionSeconds = RelativeSeconds(totalNs, 0);
    Sort();
    return isOutOfMemory_ ? Result<void>::Failure(ErrorCode::OutOfMemory) : Result<void>::Success();
}

void NetReportNotes::AddPacket(const NetReportModel& model,
                               const NetCapturedPacket& packet) noexcept {
    totals.guardedPackets += packet.isGuarded ? 1 : 0;
    if (packet.direction != NetCaptureDirection::Sent) {
        return;
    }

    ++totals.sentPackets;
    totals.cutPackets += packet.isNotesCut ? 1 : 0;
    if (!packet.notes.IsEmpty()) {
        ++totals.notedPackets;
        NoteTime(packet);
    }

    NetReportFrames frames(packet);
    while (frames.Next()) {
        AddFrame(model.NamesOf(packet), packet.connection, frames);
    }

    totals.unreadableNotes += frames.strayNotes;
}

void NetReportNotes::NoteTime(const NetCapturedPacket& packet) noexcept {
    const auto row = periodRows_.FindOrAdd(packet.connection, static_cast<uint32>(periods_.Size()));
    if (row && row.Value().outcome == InsertOutcome::AlreadyPresent) {
        periods_[*row.Value().value].lastNs = packet.timeNs; // 시각 차례로 온다
        return;
    }

    if (!row || !periods_.TryPushBack(Period{packet.timeNs, packet.timeNs})) {
        periodRows_.Erase(packet.connection);
        isOutOfMemory_ = true;
    }
}

void NetReportNotes::AddFrame(const NetSchemaNames* names, uint32 connection,
                              const NetReportFrames& frames) noexcept {
    const bool isMessage = frames.IsMessage();
    const uint64 byteCount = frames.frame.byteCount;
    if (isMessage) {
        totals.messageBytes += byteCount;
    } else if (frames.frame.kind == NetFrameKind::State || frames.frame.kind == NetFrameKind::Rpc) {
        totals.stateBytes += byteCount;
    }

    totals.unreadableNotes += frames.isNoteBad ? 1 : 0;
    if (!frames.hasNote) {
        return;
    }

    // 도중에 틀린 쪽지의 앞부분만 세지 않는다.
    NetStateNoteReader check(frames.note, frames.contentBits);
    NetStateNote first;
    const bool isExplained = check.Next(first);
    for (NetStateNote item; check.Next(item);) {
    }

    if (check.HasFailed()) {
        ++totals.unreadableNotes;
        return;
    }

    if (isMessage) {
        auto seen = seen_.Add(FragmentKey{connection, frames.message.sequence, frames.fragment});
        isOutOfMemory_ = isOutOfMemory_ || !seen;
        const bool isResent = seen && seen.Value() == InsertOutcome::AlreadyPresent;
        totals.resentMessageBytes += isResent ? byteCount : 0;
        totals.explainedMessageBytes += isExplained ? byteCount : 0;
        if (isExplained && first.kind == NetNoteKind::Record) {
            if (NetReportType* row = TypeRow(NetReportTypeName(names, first.schema))) {
                (isResent ? row->resentBits : row->bits) += frames.content.Size() * NetBitsPerByte;
            }
        }

        if (isResent || frames.fragment != 0) {
            return;
        }
    } else {
        totals.explainedStateBytes += isExplained ? byteCount : 0;
    }

    AddItems(names, frames);
}

void NetReportNotes::AddItems(const NetSchemaNames* names, const NetReportFrames& frames) noexcept {
    NetReportType* record = nullptr;
    NetStateNoteReader items(frames.note, frames.contentBits);
    for (NetStateNote item; items.Next(item);) {
        if (item.kind == NetNoteKind::Record) {
            record = TypeRow(NetReportTypeName(names, item.schema));
            if (record == nullptr) {
                return;
            }

            ++record->records;
            record->creates += item.action == NetNotedAction::Create ? 1 : 0;
            record->destroys += item.action == NetNotedAction::Destroy ? 1 : 0;
            record->bits += frames.IsMessage() ? 0 : item.bits; // 메시지의 것은 조각마다 셌다
            record->headBits += item.bits;
            continue;
        }

        if (item.kind == NetNoteKind::Part) {
            continue;
        }

        const bool isRpc = item.kind == NetNoteKind::Rpc;
        if (!item.isLoose && record != nullptr) {
            (isRpc ? record->rpcBits : record->fieldBits) += item.bits;
            record->headBits -= item.bits; // 레코드 안에 있고 겹치지 않는다
        }

        const StringView type = item.isEmpty ? StringView() : NetReportTypeName(names, item.schema);
        NetReportMember* member = MemberRow(type, NetReportMemberName(names, item), isRpc);
        if (member == nullptr) {
            return;
        }

        ++member->count;
        member->bits += item.bits;
    }
}

NetReportType* NetReportNotes::TypeRow(StringView name) noexcept {
    auto found = typeRows_.FindOrAdd(name, static_cast<uint32>(types.Size()));
    if (found && found.Value().outcome == InsertOutcome::Inserted) {
        NetReportType added;
        added.name = name;
        if (!types.TryPushBack(added)) {
            typeRows_.Erase(name);
            isOutOfMemory_ = true;
            return nullptr;
        }

        return &types.Last();
    }

    isOutOfMemory_ = isOutOfMemory_ || !found;
    return found ? &types[*found.Value().value] : nullptr;
}

NetReportMember* NetReportNotes::MemberRow(StringView type, StringView name, bool isRpc) noexcept {
    const MemberKey key{type, name, isRpc};
    auto found = memberRows_.FindOrAdd(key, static_cast<uint32>(members.Size()));
    if (found && found.Value().outcome == InsertOutcome::Inserted) {
        NetReportMember added;
        added.type = type;
        added.name = name;
        added.isRpc = isRpc;
        if (!members.TryPushBack(added)) {
            memberRows_.Erase(key);
            isOutOfMemory_ = true;
            return nullptr;
        }

        return &members.Last();
    }

    isOutOfMemory_ = isOutOfMemory_ || !found;
    return found ? &members[*found.Value().value] : nullptr;
}

void NetReportNotes::Sort() noexcept {
    algo::Sort(types.View(), [](const NetReportType& left, const NetReportType& right) noexcept {
        return left.bits != right.bits ? left.bits > right.bits
                                       : StringView::CompareBytes(left.name, right.name) < 0;
    });
    algo::Sort(members.View(),
               [](const NetReportMember& left, const NetReportMember& right) noexcept {
                   if (left.bits != right.bits) {
                       return left.bits > right.bits;
                   }

                   const int type = StringView::CompareBytes(left.type, right.type);
                   const int name = StringView::CompareBytes(left.name, right.name);
                   return type != 0 ? type < 0 : name != 0 ? name < 0 : left.isRpc < right.isRpc;
               });
    // 줄이 자리를 옮겼다.
    for (usize index = 0; index < types.Size(); ++index) {
        *typeRows_.Find(types[index].name) = static_cast<uint32>(index);
    }

    for (usize index = 0; index < members.Size(); ++index) {
        const NetReportMember& member = members[index];
        *memberRows_.Find(MemberKey{member.type, member.name, member.isRpc}) =
            static_cast<uint32>(index);
    }
}

const NetReportType* NetReportNotes::FindType(StringView name) const noexcept {
    const uint32* row = typeRows_.Find(name);
    return row == nullptr ? nullptr : &types[*row];
}

const NetReportMember* NetReportNotes::FindMember(const NetReportMember& like) const noexcept {
    const uint32* row = memberRows_.Find(MemberKey{like.type, like.name, like.isRpc});
    return row == nullptr ? nullptr : &members[*row];
}

void NetReportNotes::Write(JsonWriter& json) const noexcept {
    (void)json.BeginObject();
    for (const CountColumn& column : TotalColumns) {
        Field(json, column.key, totals.*column.value);
    }

    Field(json, "connectionSeconds", totals.connectionSeconds);
    (void)json.Key("types");
    (void)json.BeginArray();
    for (const NetReportType& type : types) {
        (void)json.BeginObject();
        Field(json, "name", type.name);
        for (const TypeColumn& column : TypeColumns) {
            Field(json, column.key, type.*column.value);
        }

        (void)json.EndObject();
    }

    (void)json.EndArray();
    (void)json.Key("members");
    (void)json.BeginArray();
    for (const NetReportMember& member : members) {
        (void)json.BeginObject();
        Field(json, "type", member.type);
        Field(json, "name", member.name);
        BoolField(json, "rpc", member.isRpc);
        Field(json, "count", member.count);
        Field(json, "bits", member.bits);
        (void)json.EndObject();
    }

    (void)json.EndArray();
    (void)json.EndObject();
}

Result<void> NetReportNotes::TryRead(JsonValue notes) noexcept {
    const auto wrong = []() noexcept { return Result<void>::Failure(ErrorCode::CorruptData); };
    for (const CountColumn& column : TotalColumns) {
        if (!ReadCount(notes, column.key, totals.*column.value)) {
            return wrong();
        }
    }

    const JsonValue seconds = notes.Find("connectionSeconds");
    const JsonValue typeList = notes.Find("types");
    const JsonValue memberList = notes.Find("members");
    if (!seconds.IsValid() || !seconds.IsNumber() || !typeList.IsValid() || !typeList.IsArray() ||
        !memberList.IsValid() || !memberList.IsArray()) {
        return wrong();
    }

    auto read = seconds.TryGetDouble();
    if (!read || read.Value() < 0.0) {
        return wrong();
    }

    totals.connectionSeconds = read.Value();
    for (usize index = 0; index < typeList.Size(); ++index) {
        NetReportType type;
        const JsonValue item = typeList.At(index);
        bool isRead = ReadName(item, "name", type.name) && FindType(type.name) == nullptr;
        for (const TypeColumn& column : TypeColumns) {
            isRead = isRead && ReadCount(item, column.key, type.*column.value);
        }

        if (!isRead) {
            return wrong();
        }

        if (NetReportType* row = TypeRow(type.name)) {
            *row = type;
        }
    }

    for (usize index = 0; index < memberList.Size(); ++index) {
        NetReportMember member;
        const JsonValue item = memberList.At(index);
        const JsonValue rpc = item.Find("rpc");
        member.isRpc = rpc.IsValid() && rpc.IsBool() && rpc.GetBool();
        if (!rpc.IsValid() || !rpc.IsBool() || !ReadName(item, "type", member.type) ||
            !ReadName(item, "name", member.name) || !ReadCount(item, "count", member.count) ||
            !ReadCount(item, "bits", member.bits) || FindMember(member) != nullptr) {
            return wrong();
        }

        if (NetReportMember* row = MemberRow(member.type, member.name, member.isRpc)) {
            *row = member;
        }
    }

    return isOutOfMemory_ ? Result<void>::Failure(ErrorCode::OutOfMemory) : Result<void>::Success();
}

void WriteNoteTables(const NetReportNotes& notes, uint32 top, TextReport& report) noexcept {
    const NetReportNoteTotals& totals = notes.totals;
    report.Line("notes: {} of {} sent packets ({:.2f}%), {} cut, {} unreadable frames, {} guarded "
                "packets",
                totals.notedPackets, totals.sentPackets,
                PercentOf(totals.notedPackets, totals.sentPackets), totals.cutPackets,
                totals.unreadableNotes, totals.guardedPackets);
    if (totals.notedPackets == 0) {
        report.Line("  this capture does not tell objects, fields and RPCs apart: "
                    "net.capture.notes was off, or nothing was sent");
        return;
    }

    report.Line("  explained: {} of {} state B ({:.2f}%), {} of {} message B ({:.2f}%), {} message "
                "B sent again",
                totals.explainedStateBytes, totals.stateBytes,
                PercentOf(totals.explainedStateBytes, totals.stateBytes),
                totals.explainedMessageBytes, totals.messageBytes,
                PercentOf(totals.explainedMessageBytes, totals.messageBytes),
                totals.resentMessageBytes);
    report.Line("  {} connections, {:.3f} connection seconds", totals.connections,
                totals.connectionSeconds);
    if (totals.unreadableNames != 0) {
        report.Line("  {} name tables are damaged or beyond the size limit: what they name is "
                    "(unknown)",
                    totals.unreadableNames);
    }

    report.Line("");
    report.Line("types (records, creates, destroys, bits, field bits, RPC bits, head bits, bits "
                "each, bits sent again)");
    report.Line("  RPC bits are apart from head bits here. net.top counts them in the head");
    for (usize index = 0; index < notes.types.Size() && index < top; ++index) {
        const NetReportType& type = notes.types[index];
        report.Line("  {} {} {} {} {} {} {} {} {} {}", Printable(type.name), type.records,
                    type.creates, type.destroys, type.bits, type.fieldBits, type.rpcBits,
                    type.headBits, type.BitsEach(), type.resentBits);
    }

    if (notes.types.Size() > top) {
        report.Line("  and {} more", notes.types.Size() - top);
    }

    report.Line("");
    report.Line("fields and RPCs (count, bits, bits each), part of the records above");
    for (usize index = 0; index < notes.members.Size() && index < top; ++index) {
        const NetReportMember& member = notes.members[index];
        report.Line("  {} {}{}{} {} {} {}", member.isRpc ? "rpc" : "field", Printable(member.type),
                    member.type.IsEmpty() ? "" : " ", Printable(member.name), member.count,
                    member.bits, member.BitsEach());
    }

    if (notes.members.Size() > top) {
        report.Line("  and {} more", notes.members.Size() - top);
    }
}

void WriteNoteCsv(const NetReportNotes& notes, TextReport& report) noexcept {
    report.Line("kind,type,name,count,creates,destroys,bits,field_bits,rpc_bits,head_bits,"
                "resent_bits");
    for (const NetReportType& type : notes.types) {
        report.Line("type,\"{}\",,{},{},{},{},{},{},{},{}", Printable(type.name), type.records,
                    type.creates, type.destroys, type.bits, type.fieldBits, type.rpcBits,
                    type.headBits, type.resentBits);
    }

    for (const NetReportMember& member : notes.members) {
        report.Line("{},\"{}\",\"{}\",{},,,{},,,,", member.isRpc ? "rpc" : "field",
                    Printable(member.type), Printable(member.name), member.count, member.bits);
    }
}

} // namespace rocks::net
