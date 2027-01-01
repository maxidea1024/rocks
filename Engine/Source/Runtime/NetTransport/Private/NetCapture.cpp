#include <NetTransport/NetCapture.h>

#include <Core/Assert.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <NetBase/NetMemory.h>
#include <NetTransport/NetFrameReader.h>
#include <NetTransport/NetMessageHead.h>
#include <Platform/Memory.h>

#include "NetWire.h"

namespace rocks::net {
namespace {

constexpr uint8 CaptureMagic[] = {'R', 'N', 'E', 'T', 'C', 'A', 'P', 0};
constexpr uint32 CaptureFormatVersion = 5;
// 항목 하나에 본문과 주석의 자리를 이만큼씩 준다. 이보다 작은 패킷만 오면 개수가 먼저 찬다.
constexpr usize CaptureBytesPerEntry = 192;

// 패킷 묶음의 flag다.
constexpr uint8 CaptureGuardedFlag = 1 << 0;
constexpr uint8 CaptureNotesCutFlag = 1 << 1;
constexpr uint8 CaptureAllFlags = CaptureGuardedFlag | CaptureNotesCutFlag;

enum class CaptureChunk : uint8 {
    Begin = 1,
    Connection = 2,
    Packet = 3,
    Event = 4,
    End = 5,
    Names = 6,
};

// 묶음 하나를 쓴다. 길이는 소멸할 때 채운다.
class CaptureChunkWriter {
public:
    CaptureChunkWriter(Array<uint8>& target, CaptureChunk kind, ErrorCode& error) noexcept
        : bytes(target), error_(&error) {
        bytes.WriteU8(static_cast<uint8>(kind));
        lengthAt_ = bytes.Size();
        bytes.WriteU32LE(0);
    }

    ~CaptureChunkWriter() noexcept {
        if (!bytes.Failed()) {
            bytes.PatchLittleEndian<uint32>(
                lengthAt_, static_cast<uint32>(bytes.Size() - lengthAt_ - sizeof(uint32)));
        }

        if (bytes.Failed() && *error_ == ErrorCode::None) {
            *error_ = bytes.Error();
        }
    }

    CaptureChunkWriter(const CaptureChunkWriter&) = delete;
    CaptureChunkWriter& operator=(const CaptureChunkWriter&) = delete;

    void WriteText(StringView text) noexcept {
        usize count = text.ByteCount();
        if (count > NetCaptureMaxTextBytes) {
            count = NetCaptureMaxTextBytes;
            // 이어지는 byte(10xxxxxx) 앞까지 물러난다.
            while (count != 0 && (static_cast<uint8>(text.Data()[count]) & 0xC0) == 0x80) {
                --count;
            }
        }

        bytes.WriteU16LE(static_cast<uint16>(count));
        bytes.WriteBytes(Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), count));
    }

    ByteWriter bytes;

private:
    ErrorCode* error_;
    usize lengthAt_ = 0;
};

StringView ReadCaptureText(ByteReader& reader) noexcept {
    const usize count = reader.ReadU16LE();
    if (count > NetCaptureMaxTextBytes) {
        reader.MarkFailed();
    }

    const Span<const uint8> bytes = reader.Take(count);
    const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    if (!text.IsValidUtf8()) {
        reader.MarkFailed();
        return {};
    }

    return text;
}

void ReadCaptureBegin(ByteReader& reader, NetCaptureVisitor& visitor) noexcept {
    NetCaptureInfo info;
    info.protocolVersion = reader.ReadU32LE();
    info.tickRate = reader.ReadU32LE();
    info.buildId = ReadCaptureText(reader);
    if (!reader.AtEnd()) {
        reader.MarkFailed();
        return;
    }

    visitor.OnBegin(info);
}

void ReadCaptureConnection(ByteReader& reader, NetCaptureVisitor& visitor) noexcept {
    NetCaptureConnection connection;
    connection.id = reader.ReadU32LE();
    connection.startNs = reader.ReadU64LE();
    const uint8 reason = reader.ReadU8();
    connection.address = ReadCaptureText(reader);
    if (reason >= NetCloseReasonCount || !reader.AtEnd()) {
        reader.MarkFailed();
        return;
    }

    connection.closeReason = static_cast<NetCloseReason>(reason);
    visitor.OnConnection(connection);
}

void ReadCaptureNames(ByteReader& reader, uint32& namesCount, NetCaptureVisitor& visitor) noexcept {
    const uint32 number = reader.ReadU32LE();
    const Span<const uint8> content = reader.Take(reader.Remaining());
    if (reader.Failed() || number != namesCount + 1) {
        reader.MarkFailed();
        return;
    }

    namesCount = number;
    visitor.OnNames(number, content);
}

// 쪽지가 모두 본문 안의 자리를 가리키는지다.
bool AreNotesSound(Span<const uint8> notes, usize bodyBytes) noexcept {
    NetPacketNoteReader reader(notes);
    uint32 offset = 0;
    Span<const uint8> note;
    while (reader.Next(offset, note)) {
        if (offset >= bodyBytes) {
            return false;
        }
    }

    return !reader.HasFailed();
}

void ReadCapturePacket(ByteReader& reader, uint32 namesCount, NetCaptureVisitor& visitor) noexcept {
    NetCapturedPacket packet;
    packet.timeNs = reader.ReadU64LE();
    packet.number = reader.ReadU64LE();
    packet.tick = reader.ReadU32LE();
    packet.connection = reader.ReadU32LE();
    packet.datagramBytes = reader.ReadU16LE();
    const uint8 direction = reader.ReadU8();
    const uint8 flags = reader.ReadU8();
    packet.namesNumber = reader.ReadU32LE();
    packet.notes = reader.Take(reader.ReadU16LE());
    packet.body = reader.Take(reader.Remaining());
    if (reader.Failed() || direction > static_cast<uint8>(NetCaptureDirection::Received) ||
        (flags & ~CaptureAllFlags) != 0 || packet.body.Size() > NetMaxBodyBytes ||
        packet.namesNumber > namesCount || !AreNotesSound(packet.notes, packet.body.Size())) {
        reader.MarkFailed();
        return;
    }

    packet.direction = static_cast<NetCaptureDirection>(direction);
    packet.isGuarded = (flags & CaptureGuardedFlag) != 0;
    packet.isNotesCut = (flags & CaptureNotesCutFlag) != 0;
    visitor.OnPacket(packet);
}

void ReadCaptureEvent(ByteReader& reader, NetCaptureVisitor& visitor) noexcept {
    NetConnectionEvent event;
    const uint32 connection = reader.ReadU32LE();
    event.timeNs = reader.ReadU64LE();
    event.tick = reader.ReadU32LE();
    event.first = reader.ReadU32LE();
    event.second = reader.ReadU32LE();
    const uint8 kind = reader.ReadU8();
    if (kind >= NetConnectionEventKindCount || !reader.AtEnd()) {
        reader.MarkFailed();
        return;
    }

    event.kind = static_cast<NetConnectionEventKind>(kind);
    visitor.OnEvent(connection, event);
}

void HideFrom(Span<uint8> body, usize begin, usize end) noexcept {
    if (begin < end) {
        platform::MemoryZero(body.Data() + begin, end - begin);
    }
}

// 사본에서 비밀을 지운다. 머리와 길이는 남으므로 지운 본문도 그대로 읽힌다.
void HideSecrets(Span<uint8> body, bool isGuarded) noexcept {
    NetFrameReader frames{Span<const uint8>(body)};
    NetFrameView frame;
    while (frames.Next(frame)) {
        if (frame.kind != NetFrameKind::Message) {
            continue;
        }

        NetBitReader content(frame.content);
        NetMessageHead head;
        // 틀린 머리도 읽은 데까지 남긴다. 지운 뒤에도 틀린 것으로 읽혀야 한다.
        (void)head.Read(content);
        if (isGuarded || head.isSecret) {
            const usize begin = static_cast<usize>(frame.content.Data() - body.Data());
            const usize headBytes = (content.BitPosition() + NetBitsPerByte - 1) / NetBitsPerByte;
            HideFrom(body, begin + headBytes, begin + frame.content.Size());
        }
    }

    // 들인 상대의 읽지 못하는 본문은 남긴다. 어긋난 직렬화와 공격을 볼 수 있는 것이 그것뿐이다.
    if (isGuarded && frames.HasFailed()) {
        const bool hasLength = !frames.HasUnknownKind() && HasFrameLength(frame.kind);
        const usize kept = hasLength ? NetFrameHeaderBytes : NetFrameKindBits / NetBitsPerByte;
        HideFrom(body, frame.byteOffset + kept, body.Size());
    }
}

} // namespace

NetCaptureRing::NetCaptureRing() noexcept
    : entries_(NetAllocator()), bytes_(NetAllocator()), names_(NetAllocator()) {
}

void NetCaptureRing::SetCapacity(usize bytes) noexcept {
    entries_.Reset();
    bytes_.Reset();
    names_.Reset();
    firstNames_ = 0;
    capacity_ = ROCKS_WITH_NET_CAPTURE && bytes > sizeof(Entry) ? bytes : 0;
    firstEntry_ = 0;
    byteBegin_ = 0;
    byteEnd_ = 0;
    count_ = 0;
}

void NetCaptureRing::DropOldest() noexcept {
    if (const Entry& oldest = entries_[firstEntry_ % entries_.Size()]; oldest.hasNames) {
        // 패킷은 뜬 차례로 밀려나므로 표도 앞에서부터 빈다.
        --names_[oldest.names - firstNames_].packets;
        while (!names_.IsEmpty() && names_[0].packets == 0) {
            (void)names_.TryRemoveAt(0);
            ++firstNames_;
        }
    }

    ++firstEntry_;
    --count_;
    byteBegin_ = count_ != 0 ? entries_[firstEntry_ % entries_.Size()].begin : byteEnd_;
}

bool NetCaptureRing::TryHold(const SharedPtr<const NetCaptureNames>& names, Entry& entry) noexcept {
    const bool isLast = !names_.IsEmpty() && names_[names_.Size() - 1].names.Get() == names.Get();
    if (!isLast && !names_.TryPushBack(HeldNames{.names = names})) {
        return false;
    }

    ++names_[names_.Size() - 1].packets;
    entry.names = firstNames_ + static_cast<uint32>(names_.Size()) - 1;
    entry.hasNames = true;
    return true;
}

void NetCaptureRing::Add(const NetCapturedPacket& packet,
                         const SharedPtr<const NetCaptureNames>& names) noexcept {
    if (capacity_ == 0) {
        return;
    }

    if (bytes_.IsEmpty()) {
        const usize fitting = capacity_ / (sizeof(Entry) + CaptureBytesPerEntry);
        const usize entryCount = fitting != 0 ? fitting : 1;
        const usize byteCount = capacity_ - entryCount * sizeof(Entry);
        // TryResize는 여유를 더 잡는다. 설정한 크기를 넘지 않게 꼭 맞게 잡아 둔다.
        if (!bytes_.TryReserve(byteCount) || !bytes_.TryResize(byteCount) ||
            !entries_.TryReserve(entryCount) || !entries_.TryResize(entryCount)) {
            SetCapacity(0);
            return;
        }
    }

    const usize bodyBytes = packet.body.Size();
    if (bodyBytes > bytes_.Size()) {
        return;
    }

    const bool hasRoom = packet.notes.Size() <= bytes_.Size() - bodyBytes;
    Span<const uint8> notes = hasRoom ? packet.notes : Span<const uint8>();
    const usize size = bodyBytes + notes.Size();

    if (count_ == entries_.Size()) {
        DropOldest();
    }

    // 본문은 끝에서 끊지 않는다. 끝에 모자라게 남은 자리는 건너뛴다.
    const usize offset = byteEnd_ % bytes_.Size();
    const usize skipped = offset + size > bytes_.Size() ? bytes_.Size() - offset : 0;
    while (count_ != 0 && byteEnd_ - byteBegin_ + skipped + size > bytes_.Size()) {
        DropOldest();
    }

    byteEnd_ += skipped;
    if (count_ == 0) {
        byteBegin_ = byteEnd_;
    }

    Entry& entry = entries_[(firstEntry_ + count_) % entries_.Size()];
    entry = Entry{.timeNs = packet.timeNs,
                  .number = packet.number,
                  .begin = byteEnd_,
                  .tick = packet.tick,
                  .connection = packet.connection,
                  .bodyBytes = static_cast<uint16>(bodyBytes),
                  .datagramBytes = packet.datagramBytes,
                  .direction = packet.direction,
                  .isGuarded = packet.isGuarded,
                  .isNotesCut = packet.isNotesCut || !hasRoom};
    if (!notes.IsEmpty() && names && !TryHold(names, entry)) {
        // 표가 없으면 번호를 읽을 수 없다.
        notes = {};
        entry.isNotesCut = true;
    }

    entry.noteBytes = static_cast<uint16>(notes.Size());
    uint8* const kept = bytes_.Data() + byteEnd_ % bytes_.Size();
    platform::MemoryCopy(kept, packet.body.Data(), bodyBytes);
    platform::MemoryCopy(kept + bodyBytes, notes.Data(), notes.Size());
    HideSecrets(Span<uint8>(kept, bodyBytes), packet.isGuarded);
    byteEnd_ += bodyBytes + notes.Size();
    ++count_;
}

NetCapturedPacket NetCaptureRing::At(uint32 index) const noexcept {
    ROCKS_ASSERT(index < count_);
    const Entry& entry = entries_[(firstEntry_ + index) % entries_.Size()];
    const uint8* const kept = bytes_.Data() + entry.begin % bytes_.Size();
    NetCapturedPacket packet;
    packet.timeNs = entry.timeNs;
    packet.number = entry.number;
    packet.tick = entry.tick;
    packet.connection = entry.connection;
    packet.datagramBytes = entry.datagramBytes;
    packet.direction = entry.direction;
    packet.isGuarded = entry.isGuarded;
    packet.isNotesCut = entry.isNotesCut;
    packet.body = Span<const uint8>(kept, entry.bodyBytes);
    packet.notes = Span<const uint8>(kept + entry.bodyBytes, entry.noteBytes);
    packet.names = entry.hasNames ? names_[entry.names - firstNames_].names.Get() : nullptr;
    return packet;
}

NetCaptureWriter::NetCaptureWriter() noexcept : bytes_(NetAllocator()), names_(NetAllocator()) {
}

void NetCaptureWriter::Begin(const NetCaptureInfo& info) noexcept {
    bytes_.Clear();
    names_.Clear();
    ByteWriter head(bytes_);
    head.WriteBytes(Span<const uint8>(CaptureMagic));
    head.WriteU32LE(CaptureFormatVersion);
    error_ = head.Error();
    if (error_ != ErrorCode::None) {
        return;
    }

    CaptureChunkWriter chunk(bytes_, CaptureChunk::Begin, error_);
    chunk.bytes.WriteU32LE(info.protocolVersion);
    chunk.bytes.WriteU32LE(info.tickRate);
    chunk.WriteText(info.buildId);
}

void NetCaptureWriter::AddConnection(const NetCaptureConnection& connection) noexcept {
    if (error_ != ErrorCode::None) {
        return;
    }

    CaptureChunkWriter chunk(bytes_, CaptureChunk::Connection, error_);
    chunk.bytes.WriteU32LE(connection.id);
    chunk.bytes.WriteU64LE(connection.startNs);
    chunk.bytes.WriteU8(static_cast<uint8>(connection.closeReason));
    chunk.WriteText(connection.address);
}

void NetCaptureWriter::AddNames(const NetCaptureNames& names, uint32& number) noexcept {
    for (usize index = 0; index < names_.Size(); ++index) {
        if (names_[index] == names.Serial()) {
            number = static_cast<uint32>(index) + 1;
            return;
        }
    }

    if (auto kept = names_.TryPushBack(names.Serial()); !kept) {
        error_ = kept.Error();
        return;
    }

    number = static_cast<uint32>(names_.Size());
    CaptureChunkWriter chunk(bytes_, CaptureChunk::Names, error_);
    chunk.bytes.WriteU32LE(number);
    chunk.bytes.WriteBytes(names.Content());
}

void NetCaptureWriter::AddPacket(const NetCapturedPacket& packet) noexcept {
    uint32 namesNumber = 0;
    if (error_ == ErrorCode::None && packet.names != nullptr) {
        AddNames(*packet.names, namesNumber);
    }

    if (error_ != ErrorCode::None) {
        return;
    }

    CaptureChunkWriter chunk(bytes_, CaptureChunk::Packet, error_);
    chunk.bytes.WriteU64LE(packet.timeNs);
    chunk.bytes.WriteU64LE(packet.number);
    chunk.bytes.WriteU32LE(packet.tick);
    chunk.bytes.WriteU32LE(packet.connection);
    chunk.bytes.WriteU16LE(packet.datagramBytes);
    chunk.bytes.WriteU8(static_cast<uint8>(packet.direction));
    chunk.bytes.WriteU8(static_cast<uint8>((packet.isGuarded ? CaptureGuardedFlag : 0) |
                                           (packet.isNotesCut ? CaptureNotesCutFlag : 0)));
    chunk.bytes.WriteU32LE(namesNumber);
    chunk.bytes.WriteU16LE(static_cast<uint16>(packet.notes.Size()));
    chunk.bytes.WriteBytes(packet.notes);
    chunk.bytes.WriteBytes(packet.body);
}

void NetCaptureWriter::AddEvent(uint32 connection, const NetConnectionEvent& event) noexcept {
    if (error_ != ErrorCode::None) {
        return;
    }

    CaptureChunkWriter chunk(bytes_, CaptureChunk::Event, error_);
    chunk.bytes.WriteU32LE(connection);
    chunk.bytes.WriteU64LE(event.timeNs);
    chunk.bytes.WriteU32LE(event.tick);
    chunk.bytes.WriteU32LE(event.first);
    chunk.bytes.WriteU32LE(event.second);
    chunk.bytes.WriteU8(static_cast<uint8>(event.kind));
}

Result<Span<const uint8>> NetCaptureWriter::TryFinish() noexcept {
    if (error_ == ErrorCode::None) {
        const CaptureChunkWriter chunk(bytes_, CaptureChunk::End, error_);
    }

    return error_ == ErrorCode::None ? Result<Span<const uint8>>::Success(bytes_.View())
                                     : Result<Span<const uint8>>::Failure(error_);
}

Result<void> TryReadNetCapture(Span<const uint8> file, NetCaptureVisitor& visitor) noexcept {
    ByteReader reader(file);
    const Span<const uint8> magic = reader.Take(sizeof(CaptureMagic));
    const uint32 version = reader.ReadU32LE();
    if (reader.Failed() ||
        !platform::MemoryEquals(magic.Data(), CaptureMagic, sizeof(CaptureMagic))) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (version != CaptureFormatVersion) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    bool begun = false;
    uint32 namesCount = 0;
    while (reader.Remaining() != 0) {
        const CaptureChunk kind = static_cast<CaptureChunk>(reader.ReadU8());
        ByteReader chunk = reader.Sub(reader.ReadU32LE());
        if (reader.Failed() || (kind == CaptureChunk::Begin) == begun) {
            break;
        }

        begun = true;
        switch (kind) {
        case CaptureChunk::Begin:
            ReadCaptureBegin(chunk, visitor);
            break;
        case CaptureChunk::Connection:
            ReadCaptureConnection(chunk, visitor);
            break;
        case CaptureChunk::Packet:
            ReadCapturePacket(chunk, namesCount, visitor);
            break;
        case CaptureChunk::Names:
            ReadCaptureNames(chunk, namesCount, visitor);
            break;
        case CaptureChunk::Event:
            ReadCaptureEvent(chunk, visitor);
            break;
        case CaptureChunk::End:
            return chunk.AtEnd() && reader.AtEnd() ? Result<void>::Success()
                                                   : Result<void>::Failure(ErrorCode::CorruptData);
        default:
            chunk.MarkFailed();
            break;
        }

        if (chunk.Failed()) {
            break;
        }
    }

    // 틀린 묶음을 만났거나 끝 표식 없이 끝났다(쓰다 만 파일).
    return Result<void>::Failure(ErrorCode::CorruptData);
}

} // namespace rocks::net
