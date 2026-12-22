#include <NetBase/NetBitReader.h>

namespace rocks::net {

uint64 NetBitReader::ReadVarUInt() noexcept {
    const usize start = bitPosition_;
    uint64 value = 0;
    for (uint32 index = 0; index < NetVarIntMaxGroups; ++index) {
        const uint64 bits = ReadBits(NetVarIntGroupBits + 1);
        if (failed_) {
            break;
        }

        const uint64 group = bits >> 1;
        const uint32 shift = index * NetVarIntGroupBits;
        const uint32 room = NetMaxFieldBits - shift;
        const bool overflows = room < NetVarIntGroupBits && (group >> room) != 0;
        const bool redundant = index != 0 && bits == 0;
        if (overflows || redundant) {
            break;
        }

        value |= group << shift;
        if ((bits & 1) == 0) {
            return value;
        }
    }

    bitPosition_ = start;
    failed_ = true;
    return 0;
}

void NetBitReader::ReadBytes(Span<uint8> target) noexcept {
    if (failed_ || target.Size() > (bitCount_ - bitPosition_) / NetBitsPerByte) {
        failed_ = failed_ || !target.IsEmpty();
        platform::MemoryZero(target.Data(), target.Size());
        return;
    }

    if (bitPosition_ % NetBitsPerByte == 0) {
        platform::MemoryCopy(target.Data(), data_ + bitPosition_ / NetBitsPerByte, target.Size());
        bitPosition_ += target.Size() * NetBitsPerByte;
        return;
    }

    for (uint8& value : target) {
        value = static_cast<uint8>(ReadBits(NetBitsPerByte));
    }
}

Span<const uint8> NetBitReader::TakeBytes(usize count) noexcept {
    if (failed_ || bitPosition_ % NetBitsPerByte != 0 ||
        count > (bitCount_ - bitPosition_) / NetBitsPerByte) {
        failed_ = true;
        return {};
    }

    const Span<const uint8> taken(data_ + bitPosition_ / NetBitsPerByte, count);
    bitPosition_ += count * NetBitsPerByte;
    return taken;
}

void NetBitReader::AlignToByte() noexcept {
    const uint32 offset = static_cast<uint32>(bitPosition_ % NetBitsPerByte);
    if (offset != 0 && ReadBits(NetBitsPerByte - offset) != 0) {
        failed_ = true;
    }
}

} // namespace rocks::net
