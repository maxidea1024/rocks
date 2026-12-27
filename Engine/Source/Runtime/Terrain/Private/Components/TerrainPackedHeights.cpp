// 높이 배열의 무손실 압축(Docs/Design/Terrain 9.7.4절).
#include "TerrainPackedHeights.h"

#include "../TerrainDeltaCoding.h"

#include <Compression/Compression.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Error.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks::terrain {

namespace {

// 저장 방식 u8, 내용 byte 수 u32 뒤에 내용이다. 내용은 차이의 상위 byte 평면과 하위 byte 평면이고,
// 압축해서 줄지 않으면 평면을 그대로 적는다.
constexpr uint8 PackedHeightsStored = 0;
constexpr uint8 PackedHeightsCompressed = 1;
constexpr int32 PackedHeightsZstdLevel = 3;
constexpr uint32 PackedHeightsBits = 16;
constexpr uint32 PackedHeightsByteBits = 8;

} // namespace

Result<void> WritePackedHeights(ByteWriter& writer, Span<const uint16> heights,
                                usize side) noexcept {
    const usize count = side * side;
    if (heights.Size() != count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<uint8> planes(TerrainAllocator());
    if (auto sized = planes.TryResize(count * sizeof(uint16)); !sized) {
        return sized;
    }

    usize index = 0;
    for (usize y = 0; y < side; ++y) {
        // 위와의 차이를 왼쪽 칸의 것과 비교하면 왼쪽 + 위 − 왼쪽 위 예측과 같다.
        uint32 left = 0;
        for (usize x = 0; x < side; ++x, ++index) {
            const uint32 above = y > 0 ? heights[index - side] : 0u;
            const uint32 up = static_cast<uint32>(heights[index]) - above;
            const uint32 code = EncodeDelta(up - left, PackedHeightsBits);
            planes[index] = static_cast<uint8>(code >> PackedHeightsByteBits);
            planes[count + index] = static_cast<uint8>(code);
            left = up;
        }
    }

    auto settings = CompressionSettings::TryMake(CompressionFormat::Zstd, PackedHeightsZstdLevel);
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    Array<uint8> compressed(TerrainAllocator());
    if (auto done = TryCompressAppend(settings.Value(), planes.View(), compressed); !done) {
        return Result<void>::Failure(done.Error());
    }

    const bool smaller = compressed.Size() < planes.Size();
    const Span<const uint8> payload = smaller ? compressed.View() : planes.View();
    writer.WriteU8(smaller ? PackedHeightsCompressed : PackedHeightsStored);
    writer.WriteU32LE(static_cast<uint32>(payload.Size()));
    writer.WriteBytes(payload);
    return writer.Status();
}

Result<void> ReadPackedHeights(ByteReader& reader, usize side, Array<uint16>& heights) noexcept {
    const usize count = side * side;
    const usize planeBytes = count * sizeof(uint16);
    const uint8 storage = reader.ReadU8();
    const uint32 payloadBytes = reader.ReadU32LE();
    const Span<const uint8> payload = reader.Take(payloadBytes);
    const bool compressed = storage == PackedHeightsCompressed;
    if (reader.Failed() || (!compressed && storage != PackedHeightsStored) ||
        (compressed ? payload.Size() >= planeBytes : payload.Size() != planeBytes)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    Array<uint8> unpacked(TerrainAllocator());
    Span<const uint8> planes = payload;
    if (compressed) {
        auto written = TryDecompressAppend(CompressionFormat::Zstd, payload, planeBytes, unpacked);
        if (!written || written.Value() != planeBytes) {
            const bool memory = !written && written.Error() == ErrorCode::OutOfMemory;
            return Result<void>::Failure(memory ? ErrorCode::OutOfMemory : ErrorCode::CorruptData);
        }

        planes = unpacked.View();
    }

    if (auto sized = heights.TryResize(count); !sized) {
        return sized;
    }

    usize index = 0;
    for (usize y = 0; y < side; ++y) {
        uint32 up = 0;
        for (usize x = 0; x < side; ++x, ++index) {
            const uint32 code = (static_cast<uint32>(planes[index]) << PackedHeightsByteBits) |
                                static_cast<uint32>(planes[count + index]);
            up += DecodeDelta(code);
            const uint32 above = y > 0 ? heights[index - side] : 0u;
            heights[index] = static_cast<uint16>(up + above);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::terrain
