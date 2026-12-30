#include <Base/Endian.h>
#include <NetBase/NetBitWriter.h>

namespace rocks::net {

void NetBitWriter::WriteBytes(Span<const uint8> bytes) noexcept {
    if (overflowed_ || bytes.Size() > (bitCapacity_ - bitPosition_) / NetBitsPerByte) {
        overflowed_ = overflowed_ || !bytes.IsEmpty();
        return;
    }

    if (bitPosition_ % NetBitsPerByte == 0) {
        platform::MemoryCopy(data_ + bitPosition_ / NetBitsPerByte, bytes.Data(), bytes.Size());
        bitPosition_ += bytes.Size() * NetBitsPerByte;
        return;
    }

    usize index = 0;
    for (; bytes.Size() - index >= sizeof(uint64); index += sizeof(uint64)) {
        PutBits(bitPosition_, LoadLittleEndian<uint64>(bytes.Data() + index), NetMaxFieldBits);
        bitPosition_ += NetMaxFieldBits;
    }

    for (; index < bytes.Size(); ++index) {
        PutBits(bitPosition_, bytes[index], NetBitsPerByte);
        bitPosition_ += NetBitsPerByte;
    }
}

void NetBitWriter::RollBack(NetBitMark mark) noexcept {
    if (mark.bitPosition > bitPosition_) {
        return;
    }

    ClearBits(mark.bitPosition, bitPosition_);
    bitPosition_ = mark.bitPosition;
    overflowed_ = mark.overflowed;
}

void NetBitWriter::PatchBits(usize bitPosition, uint64 value, uint32 bitCount) noexcept {
    if (overflowed_ || bitCount > NetMaxFieldBits || bitCount > bitPosition_ ||
        bitPosition > bitPosition_ - bitCount) {
        overflowed_ = true;
        return;
    }

    ClearBits(bitPosition, bitPosition + bitCount);
    PutBits(bitPosition, value & NetLowBitMask(bitCount), bitCount);
}

void NetBitWriter::ClearBits(usize begin, usize end) noexcept {
    while (begin < end) {
        const uint32 offset = static_cast<uint32>(begin % NetBitsPerByte);
        const usize room = NetBitsPerByte - offset;
        const uint32 count = static_cast<uint32>(end - begin < room ? end - begin : room);
        const uint64 mask = NetLowBitMask(count) << offset;
        data_[begin / NetBitsPerByte] = static_cast<uint8>(data_[begin / NetBitsPerByte] & ~mask);
        begin += count;
    }
}

} // namespace rocks::net
