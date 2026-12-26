#include <Texture/SparseVolumeTextureFrame.h>

#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Move.h>

// SVT 프레임 상주 데이터의 쓰기와 풀기다(Docs/Design/Renderer 48.11절 4).
namespace rocks {

namespace {

constexpr uint64 SvtResidentHeaderWords = 6;
constexpr uint64 SvtResidentWordsPerMip = 2;
constexpr uint64 SvtResidentWordsPerPage = 3;

// 이 개수들의 resident byte 수다. 개수는 모두 u32에서 오므로 64비트에서 넘치지 않는다.
uint64 SvtResidentBytes(uint32 mips, uint32 pages, uint32 tiles, uint32 rootBytes) noexcept {
    const uint64 words = SvtResidentHeaderWords + SvtResidentWordsPerMip * mips +
                         SvtResidentWordsPerPage * pages + uint64{tiles} + 1;
    return words * sizeof(uint32) + uint64{tiles} * sizeof(uint16) + rootBytes;
}

void SvtWriteWords(ByteWriter& writer, const Array<uint32>& words) noexcept {
    for (const uint32 word : words) {
        writer.WriteU32LE(word);
    }
}

Result<void> SvtReadWords(ByteReader& reader, usize count, Array<uint32>& out) noexcept {
    if (auto sized = out.TryResize(count); !sized) {
        return sized;
    }

    for (uint32& word : out) {
        word = reader.ReadU32LE();
    }

    return Result<void>::Success();
}

} // namespace

Result<void> EncodeSparseVolumeTextureFrame(const SparseVolumeTextureFrameData& frame,
                                            Array<uint8>& out) noexcept {
    out.Clear();
    if (auto valid = ValidateSparseVolumeTextureFrame(frame); !valid) {
        return valid;
    }

    const SparseVolumeTexturePageTopology& topology = frame.topology;
    const SparseVolumeTextureTileStreaming& streaming = frame.streaming;
    const uint32 mips = static_cast<uint32>(topology.mips.Size());
    const uint32 pages = static_cast<uint32>(topology.pageCoords.Size());
    const uint32 tiles = SparseVolumeTileCount(streaming);
    const uint32 rootBytes = static_cast<uint32>(frame.rootData.Size());
    if (auto reserved =
            out.TryReserve(static_cast<usize>(SvtResidentBytes(mips, pages, tiles, rootBytes)));
        !reserved) {
        return reserved;
    }

    ByteWriter writer(out);
    writer.WriteU32LE(SparseVolumeTextureResidentVersion);
    writer.WriteU32LE(mips);
    writer.WriteU32LE(pages);
    writer.WriteU32LE(tiles);
    writer.WriteU32LE(streaming.firstStreamingTile);
    writer.WriteU32LE(rootBytes);
    for (const SparseVolumeTextureMipPages& mip : topology.mips) {
        writer.WriteU32LE(mip.pageOffset);
        writer.WriteU32LE(mip.pageCount);
    }

    SvtWriteWords(writer, topology.pageCoords);
    SvtWriteWords(writer, topology.tileIndices);
    SvtWriteWords(writer, topology.parentIndices);
    SvtWriteWords(writer, streaming.tileDataOffsets);
    for (const uint16 count : streaming.voxelCountsA) {
        writer.WriteU16LE(count);
    }

    writer.WriteBytes(frame.rootData.View());
    return writer.Status();
}

Result<void> DecodeSparseVolumeTextureFrame(const SparseVolumeTextureHeader& header,
                                            Span<const uint8> resident, uint64 streamableBytes,
                                            SparseVolumeTextureFrameData& out) noexcept {
    ByteReader reader(resident);
    const uint32 version = reader.ReadU32LE();
    const uint32 mips = reader.ReadU32LE();
    const uint32 pages = reader.ReadU32LE();
    const uint32 tiles = reader.ReadU32LE();
    const uint32 firstStreamingTile = reader.ReadU32LE();
    const uint32 rootBytes = reader.ReadU32LE();
    // 크기가 정확히 맞으면 아래 읽기는 모자라지 않고, 틀린 개수로 메모리를 잡지도 않는다.
    if (reader.Failed() || version != SparseVolumeTextureResidentVersion ||
        mips > static_cast<uint32>(graphics::SparseVolumeMaxMipCount) ||
        SvtResidentBytes(mips, pages, tiles, rootBytes) != resident.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    out.header = header;
    out.mipCount = static_cast<int32>(mips);
    out.streamableBytes = streamableBytes;
    SparseVolumeTexturePageTopology& topology = out.topology;
    if (auto sized = topology.mips.TryResize(mips); !sized) {
        return sized;
    }

    for (SparseVolumeTextureMipPages& mip : topology.mips) {
        mip.pageOffset = reader.ReadU32LE();
        mip.pageCount = reader.ReadU32LE();
    }

    Array<uint32>* const pageArrays[] = {&topology.pageCoords, &topology.tileIndices,
                                         &topology.parentIndices};
    for (Array<uint32>* words : pageArrays) {
        if (auto read = SvtReadWords(reader, pages, *words); !read) {
            return read;
        }
    }

    SparseVolumeTextureTileStreaming& streaming = out.streaming;
    streaming.firstStreamingTile = firstStreamingTile;
    if (auto read = SvtReadWords(reader, usize{tiles} + 1, streaming.tileDataOffsets); !read) {
        return read;
    }

    if (auto sized = streaming.voxelCountsA.TryResize(tiles); !sized) {
        return sized;
    }

    for (uint16& count : streaming.voxelCountsA) {
        count = reader.ReadU16LE();
    }

    out.rootData.Clear();
    if (auto copied = out.rootData.TryAppend(reader.Take(rootBytes)); !copied) {
        return copied;
    }

    return ValidateSparseVolumeTextureFrame(out);
}

} // namespace rocks
