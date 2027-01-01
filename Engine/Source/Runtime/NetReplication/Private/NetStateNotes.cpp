#include <NetReplication/NetStateNotes.h>

#include <Core/Assert.h>

// 쪽지의 형식이다. 수는 7 bit씩 아래부터 싣는다(number).
//
//   field  := 0 gap(1) skipped(6) [number] [number(앞 항목 끝과의 차)] number(길이)
//             skipped는 앞 필드 다음 번호와의 차다. 63이면 나머지가 뒤따른다.
//   record := 0x80|flags number(앞 레코드 끝과의 차) number(길이) object schema
//   part   := 0xA0 number(부분) schema
//   rpc    := 0xC0|flags number(앞 항목 끝과의 차) number(길이) [object] [number(번호)
//   [number(부분)
//             schema]]
//   object := number(자리) generation(8)
//   schema := number(번호 + 1). 0은 모름이다
namespace rocks::net {
namespace {

constexpr uint8 RecordTag = 0x80;
constexpr uint8 PartTag = 0xA0;
constexpr uint8 RpcTag = 0xC0;
constexpr uint8 TagMask = 0xE0;
constexpr uint8 FlagMask = 0x1F;
constexpr uint8 OtherTags = 0x80; // 꺼져 있으면 필드다

constexpr uint8 FieldGapFlag = 0x40;
constexpr uint8 FieldSkipMask = 0x3F;

constexpr uint8 ActionMask = 0x03;
constexpr uint8 ControllerFlag = 0x04;
constexpr uint8 RecordFlags = ActionMask | ControllerFlag;

constexpr uint8 EmptyFlag = 0x01;
constexpr uint8 ReliableFlag = 0x02;
constexpr uint8 LooseFlag = 0x04;
constexpr uint8 RpcFlags = EmptyFlag | ReliableFlag | LooseFlag;

constexpr uint32 NoteNumberBits = 7;
constexpr uint8 MoreFlag = 0x80;
constexpr uint32 LastNumberShift = 28;

} // namespace

void NetStateNoteWriter::Put(uint8 value) noexcept {
    hasFailed_ = hasFailed_ || !out_.TryPushBack(value);
}

void NetStateNoteWriter::PutNumber(uint32 value) noexcept {
    while (value >= MoreFlag) {
        Put(static_cast<uint8>(value | MoreFlag));
        value >>= NoteNumberBits;
    }

    Put(static_cast<uint8>(value));
}

void NetStateNoteWriter::PutObject(NetObjectId object) noexcept {
    PutNumber(object.Index());
    Put(object.Generation());
}

void NetStateNoteWriter::PutSchema(uint32 schema) noexcept {
    PutNumber(schema == NetStateNote::Unknown ? 0 : schema + 1);
}

void NetStateNoteWriter::AddRecord(const NetStateNote& record) noexcept {
    ROCKS_ASSERT(record.start >= recordEnd_);
    Put(static_cast<uint8>(RecordTag | static_cast<uint8>(record.action) |
                           (record.isController ? ControllerFlag : 0)));
    PutNumber(record.start - recordEnd_);
    PutNumber(record.bits);
    PutObject(record.object);
    PutSchema(record.schema);
    cursor_ = record.start;
    recordEnd_ = record.start + record.bits;
    nextField_ = 0;
    part_ = NetStateNote::Unknown;
    schema_ = NetStateNote::Unknown;
}

void NetStateNoteWriter::AddPart(uint32 part, uint32 schema) noexcept {
    Put(PartTag);
    PutNumber(part);
    PutSchema(schema);
    nextField_ = 0;
    part_ = part;
    schema_ = schema;
}

void NetStateNoteWriter::AddField(uint32 number, uint32 start, uint32 bits) noexcept {
    ROCKS_ASSERT(number >= nextField_ && start >= cursor_ && start + bits <= recordEnd_);
    const uint32 skipped = number - nextField_;
    const bool isFar = skipped >= FieldSkipMask;
    Put(static_cast<uint8>((isFar ? FieldSkipMask : skipped) |
                           (start != cursor_ ? FieldGapFlag : 0)));
    if (isFar) {
        PutNumber(skipped - FieldSkipMask);
    }

    if (start != cursor_) {
        PutNumber(start - cursor_);
    }

    PutNumber(bits);
    cursor_ = start + bits;
    nextField_ = number + 1;
}

void NetStateNoteWriter::AddRpc(const NetStateNote& rpc) noexcept {
    if (!rpc.isLoose && !rpc.isEmpty && (rpc.part != part_ || rpc.schema != schema_)) {
        AddPart(rpc.part, rpc.schema);
    }

    const uint32 from = rpc.isLoose ? recordEnd_ : cursor_;
    ROCKS_ASSERT(rpc.start >= from);
    Put(static_cast<uint8>(RpcTag | (rpc.isEmpty ? EmptyFlag : 0) |
                           (rpc.isReliable ? ReliableFlag : 0) | (rpc.isLoose ? LooseFlag : 0)));
    PutNumber(rpc.start - from);
    PutNumber(rpc.bits);
    if (rpc.isLoose) {
        PutObject(rpc.object);
    }

    if (!rpc.isEmpty) {
        PutNumber(rpc.number);
        if (rpc.isLoose) {
            PutNumber(rpc.part);
            PutSchema(rpc.schema);
        }
    }

    cursor_ = rpc.start + rpc.bits;
    recordEnd_ = rpc.isLoose ? cursor_ : recordEnd_;
}

uint8 NetStateNoteReader::Take() noexcept {
    if (rest_.IsEmpty()) {
        hasFailed_ = true;
        return 0;
    }

    const uint8 value = rest_[0];
    rest_ = rest_.Slice(1, rest_.Size() - 1);
    return value;
}

uint32 NetStateNoteReader::TakeNumber() noexcept {
    uint64 value = 0;
    for (uint32 shift = 0; shift <= LastNumberShift; shift += NoteNumberBits) {
        const uint8 next = Take();
        value |= uint64{static_cast<uint8>(next & ~MoreFlag)} << shift;
        if ((next & MoreFlag) == 0) {
            hasFailed_ = hasFailed_ || value > NumericLimits<uint32>::Max();
            return static_cast<uint32>(value);
        }
    }

    hasFailed_ = true;
    return 0;
}

NetObjectId NetStateNoteReader::TakeObject() noexcept {
    const uint32 index = TakeNumber();
    const uint8 generation = Take();
    if (index > NetObjectId::MaxIndex) {
        hasFailed_ = true;
        return {};
    }

    return NetObjectId(index, generation);
}

uint32 NetStateNoteReader::TakeSchema() noexcept {
    const uint32 stored = TakeNumber();
    return stored == 0 ? NetStateNote::Unknown : stored - 1;
}

void NetStateNoteReader::Place(NetStateNote& note, uint64 from, uint32 gap, uint32 bits,
                               uint64 end) noexcept {
    const uint64 start = from + gap;
    // 자리는 32 bit다. 넘는 것을 자르면 앞의 것과 겹친다.
    if (start + bits > end || start + bits > NumericLimits<uint32>::Max()) {
        hasFailed_ = true;
        return;
    }

    note.start = static_cast<uint32>(start);
    note.bits = bits;
    cursor_ = start + bits;
}

void NetStateNoteReader::ReadField(uint8 tag, NetStateNote& note) noexcept {
    uint64 number = nextField_ + (tag & FieldSkipMask);
    if ((tag & FieldSkipMask) == FieldSkipMask) {
        number += TakeNumber();
    }

    const uint32 gap = (tag & FieldGapFlag) != 0 ? TakeNumber() : 0;
    const uint32 bits = TakeNumber();
    // 부분 앞에는 필드가 없다.
    if (!hasRecord_ || note.part == NetStateNote::Unknown || number >= NetStateNote::Unknown) {
        hasFailed_ = true;
        return;
    }

    note.kind = NetNoteKind::Field;
    note.number = static_cast<uint32>(number);
    nextField_ = number + 1;
    Place(note, cursor_, gap, bits, recordEnd_);
}

void NetStateNoteReader::ReadRecord(uint8 flags, NetStateNote& note) noexcept {
    const uint32 gap = TakeNumber();
    const uint32 bits = TakeNumber();
    note = NetStateNote{};
    note.object = TakeObject();
    note.schema = TakeSchema();
    note.action = static_cast<NetNotedAction>(flags & ActionMask);
    note.isController = (flags & ControllerFlag) != 0;
    if ((flags & ~RecordFlags) != 0 ||
        (flags & ActionMask) > static_cast<uint8>(NetNotedAction::Destroy)) {
        hasFailed_ = true;
        return;
    }

    Place(note, recordEnd_, gap, bits, contentBits_);
    recordEnd_ = cursor_;
    cursor_ = note.start;
    nextField_ = 0;
    hasRecord_ = true;
    record_ = note;
    record_.schema = NetStateNote::Unknown; // 부분이 정한다
}

void NetStateNoteReader::ReadPart(uint8 flags, NetStateNote& note) noexcept {
    note.kind = NetNoteKind::Part;
    note.part = TakeNumber();
    note.schema = TakeSchema();
    note.start = static_cast<uint32>(cursor_);
    note.bits = 0;
    hasFailed_ = hasFailed_ || flags != 0 || !hasRecord_ || note.part == NetStateNote::Unknown;
    nextField_ = 0;
    record_.part = note.part;
    record_.schema = note.schema;
}

void NetStateNoteReader::ReadRpc(uint8 flags, NetStateNote& note) noexcept {
    const uint32 gap = TakeNumber();
    const uint32 bits = TakeNumber();
    const bool isLoose = (flags & LooseFlag) != 0;
    if (isLoose) {
        note = NetStateNote{};
        note.object = TakeObject();
    }

    note.kind = NetNoteKind::Rpc;
    note.isLoose = isLoose;
    note.isReliable = (flags & ReliableFlag) != 0;
    note.isEmpty = (flags & EmptyFlag) != 0;
    if (!note.isEmpty) {
        note.number = TakeNumber();
        if (isLoose) {
            note.part = TakeNumber();
            note.schema = TakeSchema();
        }
    } else {
        note.part = NetStateNote::Unknown;
        note.schema = NetStateNote::Unknown;
    }

    if ((flags & ~RpcFlags) != 0 || (!isLoose && !hasRecord_) ||
        (!note.isEmpty && note.part == NetStateNote::Unknown)) {
        hasFailed_ = true;
        return;
    }

    Place(note, isLoose ? recordEnd_ : cursor_, gap, bits, isLoose ? contentBits_ : recordEnd_);
    if (isLoose) {
        // 레코드는 여기서 끝났다.
        recordEnd_ = cursor_;
        hasRecord_ = false;
    }
}

bool NetStateNoteReader::Next(NetStateNote& note) noexcept {
    if (hasFailed_ || rest_.IsEmpty()) {
        return false;
    }

    const uint8 tag = Take();
    const uint8 flags = tag & FlagMask;
    note = record_;
    if ((tag & OtherTags) == 0) {
        ReadField(tag, note);
    } else if ((tag & TagMask) == RecordTag) {
        ReadRecord(flags, note);
    } else if ((tag & TagMask) == PartTag) {
        ReadPart(flags, note);
    } else if ((tag & TagMask) == RpcTag) {
        ReadRpc(flags, note);
    } else {
        hasFailed_ = true;
    }

    return !hasFailed_;
}

} // namespace rocks::net
