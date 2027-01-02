#include <NetTransport/NetCaptureNotes.h>

#include <Base/Endian.h>
#include <Core/Move.h>
#include <NetBase/NetMemory.h>
#include <NetTransport/NetProtocol.h>
#include <Platform/Atomics.h>

namespace rocks::net {
namespace {

constexpr usize NoteHeadBytes = 2 * sizeof(uint16);
constexpr usize MaxNotesBytes = 0xFFFF;

static_assert(NetMaxBodyBytes <= 0xFFFF);

constinit uint64 LastNamesSerial = 0;

} // namespace

NetCaptureNames::NetCaptureNames(Array<uint8>&& content) noexcept
    : content_(Move(content)), serial_(platform::AtomicFetchAdd(&LastNamesSerial, uint64{1}) + 1) {
}

NetPacketNotes::NetPacketNotes() noexcept : bytes_(NetAllocator()) {
}

void NetPacketNotes::Clear() noexcept {
    bytes_.Clear();
    isCut_ = false;
}

void NetPacketNotes::Cut() noexcept {
    bytes_.Clear();
    isCut_ = true;
}

void NetPacketNotes::Add(usize frameOffset, Span<const uint8> first, Span<const uint8> second,
                         Span<const uint8> third) noexcept {
    const usize bytes = first.Size() + second.Size() + third.Size();
    if (isCut_ || bytes == 0) {
        return;
    }

    if (bytes > MaxNotesBytes - NoteHeadBytes ||
        bytes_.Size() > MaxNotesBytes - NoteHeadBytes - bytes) {
        Cut();
        return;
    }

    uint8 head[NoteHeadBytes];
    StoreLittleEndian<uint16>(head, static_cast<uint16>(frameOffset));
    StoreLittleEndian<uint16>(head + sizeof(uint16), static_cast<uint16>(bytes));
    if (!bytes_.TryAppend(Span<const uint8>(head)) || !bytes_.TryAppend(first) ||
        !bytes_.TryAppend(second) || !bytes_.TryAppend(third)) {
        Cut();
    }
}

bool NetPacketNoteReader::Next(uint32& frameOffset, Span<const uint8>& note) noexcept {
    if (hasFailed_ || rest_.IsEmpty()) {
        return false;
    }

    hasFailed_ = true;
    if (rest_.Size() < NoteHeadBytes) {
        return false;
    }

    const uint32 offset = LoadLittleEndian<uint16>(rest_.Data());
    const usize bytes = LoadLittleEndian<uint16>(rest_.Data() + sizeof(uint16));
    if (offset < nextOffset_ || bytes == 0 || bytes > rest_.Size() - NoteHeadBytes) {
        return false;
    }

    hasFailed_ = false;
    frameOffset = offset;
    nextOffset_ = offset + 1;
    note = rest_.Slice(NoteHeadBytes, bytes);
    rest_ = rest_.Slice(NoteHeadBytes + bytes, rest_.Size() - NoteHeadBytes - bytes);
    return true;
}

void NetMessageNoteHead::Write(uint8 (&bytes)[ByteCount]) const noexcept {
    StoreLittleEndian<uint32>(bytes, sequence);
    StoreLittleEndian<uint32>(bytes + sizeof(uint32), byteCount);
}

bool NetMessageNoteHead::Read(Span<const uint8>& note) noexcept {
    if (note.Size() < ByteCount) {
        return false;
    }

    sequence = LoadLittleEndian<uint32>(note.Data());
    byteCount = LoadLittleEndian<uint32>(note.Data() + sizeof(uint32));
    note = note.Slice(ByteCount, note.Size() - ByteCount);
    return true;
}

} // namespace rocks::net
