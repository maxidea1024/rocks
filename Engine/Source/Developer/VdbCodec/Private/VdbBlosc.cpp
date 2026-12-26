#include "VdbInternal.h"

#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>

namespace rocks::vdb::detail {
namespace {

constexpr uint8 BloscFormatVersion = 2;
constexpr uint8 BloscShuffle = 0x01;
constexpr uint8 BloscStored = 0x02;
constexpr uint8 BloscBitShuffle = 0x04;
constexpr uint8 BloscReserved = 0x08;
constexpr uint8 BloscDoNotSplit = 0x10;
constexpr uint32 BloscCodecShift = 5;
constexpr uint8 BloscCodecLz4 = 1;
// 블록을 성분 byte별로 나누는 조건이다(blosc.c MAX_SPLITS·MIN_BUFFERSIZE).
constexpr usize BloscMaxSplits = 16;
constexpr usize BloscMinSplitBytes = 128;

Result<void> BloscUnsupported() noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

// byte shuffle을 되돌린다: source는 원소의 첫 byte 전부, 둘째 byte 전부, …이고 남는 byte는
// 그대로다.
void Unshuffle(Span<const uint8> source, usize typeSize, Span<uint8> output) noexcept {
    const usize count = source.Size() / typeSize;
    for (usize byte = 0; byte < typeSize; ++byte) {
        const uint8* plane = source.Data() + byte * count;
        uint8* target = output.Data() + byte;
        for (usize element = 0; element < count; ++element) {
            target[element * typeSize] = plane[element];
        }
    }

    const usize whole = count * typeSize;
    if (whole != source.Size()) {
        platform::MemoryCopy(output.Data() + whole, source.Data() + whole, source.Size() - whole);
    }
}

} // namespace

Result<void> DecodeBlosc(Span<const uint8> frame, Span<uint8> output, Decompressor& lz4,
                         Array<uint8>& scratch) noexcept {
    ByteReader reader(frame);
    const uint8 version = reader.ReadU8();
    reader.Skip(1); // codec 판
    const uint8 flags = reader.ReadU8();
    const usize typeSize = reader.ReadU8();
    const usize byteCount = reader.ReadU32LE();
    const usize blockSize = reader.ReadU32LE();
    const usize frameBytes = reader.ReadU32LE();
    if (reader.Failed() || byteCount != output.Size() || frameBytes != frame.Size()) {
        return Corrupt();
    }

    if (byteCount == 0) {
        return Result<void>::Success();
    }

    if (version != BloscFormatVersion || (flags & (BloscBitShuffle | BloscReserved)) != 0) {
        return BloscUnsupported();
    }

    if ((flags & BloscStored) != 0) {
        const Span<const uint8> stored = reader.Take(byteCount);
        if (reader.Failed()) {
            return Corrupt();
        }

        platform::MemoryCopy(output.Data(), stored.Data(), byteCount);
        return Result<void>::Success();
    }

    if ((flags >> BloscCodecShift) != BloscCodecLz4) {
        return BloscUnsupported();
    }

    if (typeSize == 0 || blockSize == 0 || blockSize > byteCount) {
        return Corrupt();
    }

    const usize blockCount = (byteCount + blockSize - 1) / blockSize;
    if (blockCount > reader.Remaining() / sizeof(uint32)) {
        return Corrupt();
    }

    const bool shuffled = (flags & BloscShuffle) != 0 && typeSize > 1;
    if (shuffled) {
        scratch.Clear();
        if (auto grown = scratch.TryAppendUninitialized(blockSize); !grown) {
            return Result<void>::Failure(grown.Error());
        }
    }

    for (usize block = 0; block < blockCount; ++block) {
        const usize begin = block * blockSize;
        const usize bytes = math::Min(blockSize, byteCount - begin);
        const bool leftover = bytes != blockSize;
        const Span<uint8> target(output.Data() + begin, bytes);
        const Span<uint8> decoded = shuffled ? Span<uint8>(scratch.Data(), bytes) : target;

        const bool split = (flags & BloscDoNotSplit) == 0 && typeSize <= BloscMaxSplits &&
                           blockSize / typeSize >= BloscMinSplitBytes && !leftover;
        const usize splitCount = split ? typeSize : 1;
        if (bytes % splitCount != 0) {
            return Corrupt();
        }

        ByteReader blockReader(frame);
        blockReader.Seek(reader.ReadU32LE());
        const usize splitBytes = bytes / splitCount;
        for (usize index = 0; index < splitCount; ++index) {
            const Span<const uint8> packed = blockReader.Take(blockReader.ReadU32LE());
            const Span<uint8> part(decoded.Data() + index * splitBytes, splitBytes);
            if (blockReader.Failed()) {
                return Corrupt();
            }

            if (packed.Size() == splitBytes) {
                platform::MemoryCopy(part.Data(), packed.Data(), splitBytes);
                continue;
            }

            auto written = lz4.TryDecompress(packed, part);
            if (!written && written.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(written.Error());
            }

            if (!written || written.Value() != splitBytes) {
                return Corrupt();
            }
        }

        if (shuffled) {
            Unshuffle(Span<const uint8>(decoded.Data(), bytes), typeSize, target);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::vdb::detail
