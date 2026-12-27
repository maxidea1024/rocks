#include "NetSumReferences.h"

#include <Core/Text/NamePool.h>
#include <NetBase/NetBits.h>

namespace rocks::net {

void NetSumReferences::WriteObject(NetBitWriter& writer,
                                   const NetObjectReference& reference) noexcept {
    constexpr uint32 WordBits = sizeof(uint32) * NetBitsPerByte;
    writer.WriteBits(reference.object.value, WordBits);
    if (!reference.IsPlaced()) {
        writer.WriteBits(reference.part, WordBits);
        return;
    }

    const NetPlacedName name = PlacedNameOf(reference);
    WriteClass(writer, name.entity);
    writer.WriteBits(name.index, WordBits);
    writer.WriteBits(name.layout, WordBits);
}

NetPlacedName NetSumReferences::PlacedNameOf(const NetObjectReference& reference) noexcept {
    return placed_.At(reference.part).name;
}

void NetSumReferences::WriteName(NetBitWriter& writer, Name name) noexcept {
    uint8 bytes[NameKey::EncodedBytes] = {};
    if (!name.IsNone()) {
        TextOf(name).Key().Encode(bytes);
    }

    writer.WriteBytes(bytes);
}

void NetSumReferences::WriteAsset(NetBitWriter& writer, AssetId asset) noexcept {
    WriteClass(writer, asset.value);
}

void NetSumReferences::WriteClass(NetBitWriter& writer, TypeId type) noexcept {
    writer.WriteBits(type.high, NetMaxFieldBits);
    writer.WriteBits(type.low, NetMaxFieldBits);
}

} // namespace rocks::net
