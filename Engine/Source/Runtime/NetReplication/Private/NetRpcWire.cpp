#include "NetRpcWire.h"

#include "NetStateWire.h"

namespace rocks::net {
namespace {

constexpr uint32 WorldEpochBits = 4;
constexpr uint32 IndexBitsBits = 5;
constexpr uint32 GenerationBits = NetObjectId::GenerationBits;
constexpr uint32 BasePartBits = 8;
constexpr uint32 NumberBits = 8;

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
    writer.WriteBool(item.reliable);
    if (item.reliable) {
        writer.WriteBits(item.sequence, NetRpcSequenceBits);
        writer.WriteBool(item.live);
        if (!item.live) {
            return;
        }
    }

    const bool added = item.part >= NetObjectReference::AddedPart;
    writer.WriteBool(added);
    if (added) {
        writer.WriteBits(item.part - NetObjectReference::AddedPart, NetPartSerialBits);
    } else {
        writer.WriteBits(item.part, BasePartBits);
    }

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
    item.reliable = reader.ReadBool();
    if (item.reliable) {
        item.sequence = static_cast<uint16>(reader.ReadBits(NetRpcSequenceBits));
        item.live = reader.ReadBool();
        if (!item.live) {
            return item;
        }
    }

    if (reader.ReadBool()) {
        const auto serial = static_cast<uint32>(reader.ReadBits(NetPartSerialBits));
        if (serial == 0) {
            reader.MarkFailed();
        }

        item.part = NetObjectReference::AddedPart + serial;
    } else {
        item.part = static_cast<uint32>(reader.ReadBits(BasePartBits));
    }

    item.number = static_cast<uint8>(reader.ReadBits(NumberBits));
    item.length = static_cast<uint32>(reader.ReadBits(NetRpcLengthBits));
    if (item.length > reader.RemainingBits()) {
        reader.MarkFailed();
    }

    return item;
}

} // namespace rocks::net
