#include "NetRpcWire.h"

#include "NetStateWire.h"

namespace rocks::net {
namespace {

constexpr uint32 WorldEpochBits = 4;
constexpr uint32 IndexBitsBits = 5;
constexpr uint32 GenerationBits = NetObjectId::GenerationBits;
constexpr uint32 BasePartBits = 8;
constexpr uint32 NumberBits = 8;
constexpr uint32 ShortLengthBits = 7;

void WritePart(NetBitWriter& writer, uint32 part) noexcept {
    const bool added = part >= NetObjectReference::AddedPart;
    writer.WriteBool(added);
    if (added) {
        writer.WriteBits(part - NetObjectReference::AddedPart, NetPartSerialBits);
    } else {
        writer.WriteBits(part, BasePartBits);
    }
}

uint32 ReadPart(NetBitReader& reader) noexcept {
    if (!reader.ReadBool()) {
        return static_cast<uint32>(reader.ReadBits(BasePartBits));
    }

    const auto serial = static_cast<uint32>(reader.ReadBits(NetPartSerialBits));
    if (serial == 0) {
        reader.MarkFailed();
    }

    return NetObjectReference::AddedPart + serial;
}

// 거짓이면 빈 순번이라 뒤가 없다.
bool WriteOrder(NetBitWriter& writer, const NetRpcItem& item) noexcept {
    writer.WriteBool(item.reliable);
    if (item.reliable) {
        writer.WriteBits(item.sequence, NetRpcSequenceBits);
        writer.WriteBool(item.live);
    }

    return !item.reliable || item.live;
}

bool ReadOrder(NetBitReader& reader, NetRpcItem& item) noexcept {
    item.reliable = reader.ReadBool();
    if (item.reliable) {
        item.sequence = static_cast<uint16>(reader.ReadBits(NetRpcSequenceBits));
        item.live = reader.ReadBool();
    }

    return item.live;
}

void ReadCall(NetBitReader& reader, NetRpcItem& item, uint32 lengthBits) noexcept {
    item.length = static_cast<uint32>(reader.ReadBits(lengthBits));
    if (item.length > reader.RemainingBits()) {
        reader.MarkFailed();
    }
}

} // namespace

void WriteRpcHeader(NetBitWriter& writer, uint8 worldEpoch, uint32 indexBits) noexcept {
    writer.WriteBits(worldEpoch, WorldEpochBits);
    writer.WriteBits(indexBits, IndexBitsBits);
}

NetRpcHeader ReadRpcHeader(NetBitReader& reader) noexcept {
    NetRpcHeader header;
    header.worldEpoch = static_cast<uint8>(reader.ReadBits(WorldEpochBits));
    header.indexBits = static_cast<uint32>(reader.ReadBits(IndexBitsBits));
    return header;
}

void WriteRpcItem(NetBitWriter& writer, const NetRpcItem& item, uint32 indexBits) noexcept {
    writer.WriteBool(true);
    writer.WriteBits(item.object.Index(), indexBits);
    writer.WriteBits(item.object.Generation(), GenerationBits);
    writer.WriteBits(item.stream, NetRpcStreamBits);
    if (!WriteOrder(writer, item)) {
        return;
    }

    WritePart(writer, item.part);
    writer.WriteBits(item.number, NumberBits);
    writer.WriteBits(item.length, NetRpcLengthBits);
}

NetRpcItem ReadRpcItem(NetBitReader& reader, uint32 indexBits, uint32 maxObjects) noexcept {
    NetRpcItem item;
    const auto index = static_cast<uint32>(reader.ReadBits(indexBits));
    if (index == 0 || index >= maxObjects) {
        reader.MarkFailed();
        return item;
    }

    item.object = NetObjectId(index, static_cast<uint8>(reader.ReadBits(GenerationBits)));
    item.stream = static_cast<uint8>(reader.ReadBits(NetRpcStreamBits));
    if (!ReadOrder(reader, item)) {
        return item;
    }

    item.part = ReadPart(reader);
    item.number = static_cast<uint8>(reader.ReadBits(NumberBits));
    ReadCall(reader, item, NetRpcLengthBits);
    return item;
}

void WriteRpcBits(NetBitWriter& writer, Span<const uint8> bits, uint32 length) noexcept {
    const usize whole = length / NetBitsPerByte;
    writer.WriteBytes(bits.Slice(0, whole));
    if (const uint32 rest = length % NetBitsPerByte; rest != 0) {
        writer.WriteBits(bits[whole], rest);
    }
}

void WriteRecordRpc(NetBitWriter& writer, const NetRpcItem& item) noexcept {
    writer.WriteBool(true);
    if (!WriteOrder(writer, item)) {
        return;
    }

    writer.WriteBool(item.part != 0);
    if (item.part != 0) {
        WritePart(writer, item.part);
    }

    const bool isLong = item.length >= uint32{1} << ShortLengthBits;
    writer.WriteBits(item.number, NumberBits);
    writer.WriteBool(isLong);
    writer.WriteBits(item.length, isLong ? NetRpcLengthBits : ShortLengthBits);
}

NetRpcItem ReadRecordRpc(NetBitReader& reader) noexcept {
    NetRpcItem item;
    if (!ReadOrder(reader, item)) {
        return item;
    }

    if (reader.ReadBool()) {
        item.part = ReadPart(reader);
        if (item.part == 0) {
            reader.MarkFailed(); // 루트는 앞의 bit로 온다
        }
    }

    item.number = static_cast<uint8>(reader.ReadBits(NumberBits));
    ReadCall(reader, item, reader.ReadBool() ? NetRpcLengthBits : ShortLengthBits);
    return item;
}

} // namespace rocks::net
