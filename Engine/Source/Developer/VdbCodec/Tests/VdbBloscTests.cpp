#include "../Private/VdbInternal.h"

#include <Base/InitializerList.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// Blosc frame 풀기다(Docs/Design/Renderer 48.11절 3). OpenVDB 자신은 블록 하나·typesize 4로만
// 쓰므로 (VdbGoldenTests가 대조한다) 여기서는 다른 쓰기 도구가 낼 수 있는 모양을 만들어 본다.
using namespace rocks;
namespace vdb_blosc_tests_file {

namespace {

struct Frame {
    usize typeSize = 4;
    usize blockSize = 2048;
    bool shuffle = true;
    bool split = true;
    // 조각을 LZ4로 줄인다(아니면 조각을 그대로 저장한다).
    bool compress = true;
};

constexpr uint8 Lz4Codec = 1 << 5;
constexpr usize MaxSplits = 16;
constexpr usize MinSplitBytes = 128;

// c-blosc 1.x가 쓰는 frame을 만든다.
bool Encode(const Frame& frame, Span<const uint8> source, Array<uint8>& out) noexcept {
    out.Clear();
    Allocator& allocator = out.GetAllocator();
    auto settings = CompressionSettings::TryDefault(CompressionFormat::Lz4);
    Array<uint8> block(allocator);
    Array<uint8> packed(allocator);
    ByteWriter writer(out);
    writer.WriteU8(2);
    writer.WriteU8(1);
    writer.WriteU8(
        static_cast<uint8>((frame.shuffle ? 1 : 0) | (frame.split ? 0 : 0x10) | Lz4Codec));
    writer.WriteU8(static_cast<uint8>(frame.typeSize));
    writer.WriteU32LE(static_cast<uint32>(source.Size()));
    writer.WriteU32LE(static_cast<uint32>(frame.blockSize));
    writer.WriteU32LE(0);
    const usize blocks = (source.Size() + frame.blockSize - 1) / frame.blockSize;
    for (usize index = 0; index < blocks; ++index) {
        writer.WriteU32LE(0);
    }

    for (usize index = 0; index < blocks; ++index) {
        const usize begin = index * frame.blockSize;
        const usize bytes = math::Min(frame.blockSize, source.Size() - begin);
        const usize elements = bytes / frame.typeSize;
        if (!block.TryResize(bytes)) {
            return false;
        }

        for (usize at = 0; at < bytes; ++at) {
            const bool whole = frame.shuffle && at < elements * frame.typeSize;
            const usize target =
                whole ? (at % frame.typeSize) * elements + at / frame.typeSize : at;
            block[target] = source[begin + at];
        }

        writer.PatchLittleEndian<uint32>(16 + index * 4, static_cast<uint32>(writer.Size()));
        const bool split = frame.split && frame.typeSize <= MaxSplits &&
                           frame.blockSize / frame.typeSize >= MinSplitBytes &&
                           bytes == frame.blockSize;
        const usize parts = split ? frame.typeSize : 1;
        for (usize part = 0; part < parts; ++part) {
            const Span<const uint8> piece =
                block.View().Slice(part * (bytes / parts), bytes / parts);
            packed.Clear();
            if (!TryCompressAppend(settings.Value(), piece, packed)) {
                return false;
            }

            const bool smaller = frame.compress && packed.Size() < piece.Size();
            const Span<const uint8> stored = smaller ? packed.View() : piece;
            writer.WriteU32LE(static_cast<uint32>(stored.Size()));
            writer.WriteBytes(stored);
        }
    }

    writer.PatchLittleEndian<uint32>(12, static_cast<uint32>(writer.Size()));
    return static_cast<bool>(writer.Status());
}

} // namespace

TEST(VdbBlosc_BlocksAndSplits) {
    constexpr usize SourceBytes = 9001;
    SystemAllocator allocator;
    {
        Array<uint8> source(allocator);
        for (usize index = 0; index < SourceBytes; ++index) {
            REQUIRE(source.TryPushBack(static_cast<uint8>((index * index / 700) ^ (index % 4))));
        }

        auto lz4 = Decompressor::TryCreate(CompressionFormat::Lz4, allocator);
        REQUIRE(lz4);
        Array<uint8> frameBytes(allocator);
        Array<uint8> decoded(allocator);
        Array<uint8> scratch(allocator);
        for (const usize typeSize : {usize{1}, usize{3}, usize{4}, usize{8}, usize{32}}) {
            for (const usize blockUnits : {usize{16}, usize{256}, usize{1200}}) {
                for (uint32 flags = 0; flags < 8; ++flags) {
                    Frame frame;
                    frame.typeSize = typeSize;
                    frame.blockSize = math::Min(typeSize * blockUnits, SourceBytes);
                    frame.shuffle = (flags & 1) != 0;
                    frame.split = (flags & 2) != 0 && frame.blockSize % typeSize == 0;
                    frame.compress = (flags & 4) != 0;
                    REQUIRE(Encode(frame, source.View(), frameBytes));
                    REQUIRE(decoded.TryResize(SourceBytes));
                    platform::MemorySet(decoded.Data(), 0, decoded.Size());
                    CHECK(vdb::detail::DecodeBlosc(frameBytes.View(),
                                                   Span<uint8>(decoded.Data(), decoded.Size()),
                                                   lz4.Value(), scratch));
                    CHECK(platform::MemoryCompare(decoded.Data(), source.Data(), SourceBytes) == 0);
                }
            }
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(VdbBlosc_RefusedFrames) {
    constexpr usize SourceBytes = 4096;
    constexpr usize FlagsOffset = 2;
    SystemAllocator allocator;
    Array<uint8> source(allocator);
    for (usize index = 0; index < SourceBytes; ++index) {
        REQUIRE(source.TryPushBack(static_cast<uint8>(index / 16)));
    }

    auto lz4 = Decompressor::TryCreate(CompressionFormat::Lz4, allocator);
    REQUIRE(lz4);
    Array<uint8> frame(allocator);
    Array<uint8> decoded(allocator);
    Array<uint8> scratch(allocator);
    REQUIRE(Encode(Frame(), source.View(), frame) && decoded.TryResize(SourceBytes));
    const Span<uint8> output(decoded.Data(), decoded.Size());
    const auto decode = [&](Span<const uint8> bytes) noexcept {
        auto read = vdb::detail::DecodeBlosc(bytes, output, lz4.Value(), scratch);
        return read ? ErrorCode::None : read.Error();
    };
    CHECK(decode(frame.View()) == ErrorCode::None);

    // bit shuffle, 예약 bit, 다른 codec이다.
    const uint8 flags = frame[FlagsOffset];
    for (const uint8 refused : {static_cast<uint8>(flags | 0x04), static_cast<uint8>(flags | 0x08),
                                uint8{0x01}, uint8{0x81}}) {
        frame[FlagsOffset] = refused;
        CHECK(decode(frame.View()) == ErrorCode::Unsupported);
    }

    frame[FlagsOffset] = flags;
    // 다른 판의 frame과, 남은 byte로 담을 수 없는 블록 수다.
    constexpr usize BlockSizeOffset = 8;
    const uint8 version = frame[0];
    frame[0] = 3;
    CHECK(decode(frame.View()) == ErrorCode::Unsupported);
    frame[0] = version;
    const uint8 blockSizeHigh = frame[BlockSizeOffset + 1];
    REQUIRE(frame[BlockSizeOffset] == 0 && blockSizeHigh != 0);
    frame[BlockSizeOffset] = 1;
    frame[BlockSizeOffset + 1] = 0;
    CHECK(decode(frame.View()) == ErrorCode::CorruptData);
    frame[BlockSizeOffset] = 0;
    CHECK(decode(frame.View()) == ErrorCode::CorruptData);
    frame[BlockSizeOffset + 1] = blockSizeHigh;
    for (usize size = 0; size < frame.Size(); size += 7) {
        CHECK(decode(frame.View().Slice(0, size)) == ErrorCode::CorruptData);
    }

    // 원본 크기가 기대와 다르다.
    CHECK(vdb::detail::DecodeBlosc(frame.View(), Span<uint8>(decoded.Data(), SourceBytes - 1),
                                   lz4.Value(), scratch)
              .Error() == ErrorCode::CorruptData);
    for (usize offset = 3; offset < frame.Size(); ++offset) {
        frame[offset] ^= 0xFF;
        const ErrorCode error = decode(frame.View());
        CHECK(error == ErrorCode::None || error == ErrorCode::CorruptData);
        frame[offset] ^= 0xFF;
    }

    // 압축하지 않은 frame이다(memcpy flag).
    Array<uint8> stored(allocator);
    ByteWriter writer(stored);
    writer.WriteU8(2);
    writer.WriteU8(1);
    writer.WriteU8(0x02 | Lz4Codec);
    writer.WriteU8(4);
    writer.WriteU32LE(static_cast<uint32>(SourceBytes));
    writer.WriteU32LE(static_cast<uint32>(SourceBytes));
    writer.WriteU32LE(static_cast<uint32>(SourceBytes + 16));
    writer.WriteBytes(source.View());
    REQUIRE(writer.Status());
    CHECK(decode(stored.View()) == ErrorCode::None);
    CHECK(platform::MemoryCompare(decoded.Data(), source.Data(), SourceBytes) == 0);
}

} // namespace vdb_blosc_tests_file
