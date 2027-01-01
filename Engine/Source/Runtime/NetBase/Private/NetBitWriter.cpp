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
    constexpr uint32 HalfBits = sizeof(uint32) * NetBitsPerByte;
    for (; bytes.Size() - index >= sizeof(uint32); index += sizeof(uint32)) {
        AppendBits(LoadLittleEndian<uint32>(bytes.Data() + index), HalfBits);
    }

    for (; index < bytes.Size(); ++index) {
        AppendBits(bytes[index], NetBitsPerByte);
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
        // 레코드 하나를 통째로 되돌리는 일이 많다.
        if (begin % NetBitsPerByte == 0 && end - begin >= NetBitsPerByte) {
            const usize bytes = (end - begin) / NetBitsPerByte;
            platform::MemoryZero(data_ + begin / NetBitsPerByte, bytes);
            begin += bytes * NetBitsPerByte;
            continue;
        }

        const uint32 offset = static_cast<uint32>(begin % NetBitsPerByte);
        const usize room = NetBitsPerByte - offset;
        const uint32 count = static_cast<uint32>(end - begin < room ? end - begin : room);
        const uint64 mask = NetLowBitMask(count) << offset;
        data_[begin / NetBitsPerByte] = static_cast<uint8>(data_[begin / NetBitsPerByte] & ~mask);
        begin += count;
    }
}

} // namespace rocks::net
