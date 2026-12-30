#pragma once

#include <Base/Guid.h>
#include <NetBase/NetBitReader.h>
#include <NetBase/NetBitWriter.h>
#include <NetBase/NetBits.h>

// Guid를 줄이지 않고 128 bit로 싣는다.
namespace rocks::net {

inline void WriteGuid(NetBitWriter& writer, const Guid& value) noexcept {
    writer.WriteBits(value.high, NetMaxFieldBits);
    writer.WriteBits(value.low, NetMaxFieldBits);
}

inline Guid ReadGuid(NetBitReader& reader) noexcept {
    Guid value;
    value.high = reader.ReadBits(NetMaxFieldBits);
    value.low = reader.ReadBits(NetMaxFieldBits);
    return value;
}

} // namespace rocks::net
