#include "NetSumReferences.h"

#include <Core/Text/NamePool.h>
#include <NetBase/NetBits.h>

namespace rocks::net {

void NetSumReferences::WriteObject(NetBitWriter& writer,
                                   const NetObjectReference& reference) noexcept {
    writer.WriteBits(reference.object.value, sizeof(uint32) * NetBitsPerByte);
    writer.WriteBits(reference.part, sizeof(uint32) * NetBitsPerByte);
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
