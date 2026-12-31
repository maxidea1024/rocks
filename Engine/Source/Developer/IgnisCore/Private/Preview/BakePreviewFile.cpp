#include <IgnisCore/Preview/BakePreviewFile.h>

#include <Base/Endian.h>
#include <ContentHashing/ContentHasher.h>
#include <IgnisCore/Backend/BakeWorkUnit.h>
#include <Platform/Memory.h>

#include "../Backend/BakeFileArchive.h"

namespace rocks::ignis {

namespace BakePreviewFile_cpp {

constexpr usize HeaderBytes = 48;
constexpr usize TileHeaderBytes = 28;
constexpr usize HalfBytesPerTexel = BakePreviewChannels * sizeof(Float16);
static_assert(IsLittleEndian && sizeof(Color) == 4, "texels are stored as they are in memory");

// texel 수에서 tile 하나가 차지하는 byte다.
constexpr usize TileBytes(usize texels, bool hasSky) noexcept {
    return TileHeaderBytes + texels * (HalfBytesPerTexel * 2 + (hasSky ? sizeof(Color) : 0));
}

bool IsTileSize(const BakeTexelRect& rect) noexcept {
    return rect.width >= 1 && rect.width <= BakeTileSize && rect.height >= 1 &&
           rect.height <= BakeTileSize;
}

bool IsValidTile(const BakePreviewTile& tile) noexcept {
    const usize texels = tile.rect.TexelCount();
    return IsTileSize(tile.rect) && tile.color.Size() == texels * BakePreviewChannels &&
           tile.direction.Size() == texels * BakePreviewChannels &&
           (tile.skyOcclusion.IsEmpty() || tile.skyOcclusion.Size() == texels);
}

template <class T>
void WriteTexels(BakeFileWriter& writer, const Array<T>& texels) noexcept {
    writer.Raw(Span<const uint8>(reinterpret_cast<const uint8*>(texels.Data()),
                                 texels.Size() * sizeof(T)));
}

template <class T>
ErrorCode ReadTexels(BakeFileReader& reader, usize count, Array<T>& out) noexcept {
    const Span<const uint8> bytes = reader.Raw(count * sizeof(T));
    if (reader.Failed()) {
        return ErrorCode::CorruptData;
    }

    if (!out.TryResize(count)) {
        return ErrorCode::OutOfMemory;
    }

    platform::MemoryCopy(out.Data(), bytes.Data(), bytes.Size());
    return ErrorCode::None;
}

ErrorCode ReadTile(BakeFileReader& reader, Span<const BakeAllocation> allocations,
                   BakePreviewTile& out) noexcept {
    out.allocation = reader.U32();
    out.rect.x = reader.U32();
    out.rect.y = reader.U32();
    out.rect.width = reader.U32();
    out.rect.height = reader.U32();
    out.sampleCount = reader.U32();
    const uint32 hasSky = reader.U32();
    if (reader.Failed() || hasSky > 1 || out.allocation >= allocations.Size() ||
        !IsTileSize(out.rect)) {
        return ErrorCode::CorruptData;
    }

    const uint32 resolution = allocations[out.allocation].resolution;
    if (out.rect.x >= resolution || out.rect.width > resolution - out.rect.x ||
        out.rect.y >= resolution || out.rect.height > resolution - out.rect.y) {
        return ErrorCode::CorruptData;
    }

    const usize texels = out.rect.TexelCount();
    if (const ErrorCode error = ReadTexels(reader, texels * BakePreviewChannels, out.color);
        error != ErrorCode::None) {
        return error;
    }

    if (const ErrorCode error = ReadTexels(reader, texels * BakePreviewChannels, out.direction);
        error != ErrorCode::None) {
        return error;
    }

    return ReadTexels(reader, hasSky != 0 ? texels : 0, out.skyOcclusion);
}

Result<BakePreviewFile> FailedRead(ErrorCode error) noexcept {
    return Result<BakePreviewFile>::Failure(error);
}

} // namespace BakePreviewFile_cpp

Result<void> WriteBakePreviewFile(const BakePreviewFile& file, Array<uint8>& out) noexcept {
    using namespace BakePreviewFile_cpp;
    if (file.tiles.IsEmpty() || file.tiles.Size() > MaxBakePreviewTiles) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize bytes = HeaderBytes + ContentHash::Bytes;
    for (const BakePreviewTile& tile : file.tiles) {
        if (!IsValidTile(tile)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        bytes += TileBytes(tile.rect.TexelCount(), !tile.skyOcclusion.IsEmpty());
    }

    BakeFileWriter writer(out.GetAllocator());
    if (auto reserved = writer.Reserve(bytes); !reserved) {
        return reserved;
    }

    writer.Raw(Span<const uint8>(BakePreviewFileMagic));
    writer.U32(BakePreviewFileFormatVersion);
    writer.Hash(file.sceneRevision);
    writer.U32(file.number);
    writer.U32(static_cast<uint32>(file.tiles.Size()));
    for (const BakePreviewTile& tile : file.tiles) {
        writer.U32(tile.allocation);
        writer.U32(tile.rect.x);
        writer.U32(tile.rect.y);
        writer.U32(tile.rect.width);
        writer.U32(tile.rect.height);
        writer.U32(tile.sampleCount);
        writer.U32(tile.skyOcclusion.IsEmpty() ? 0 : 1);
        WriteTexels(writer, tile.color);
        WriteTexels(writer, tile.direction);
        WriteTexels(writer, tile.skyOcclusion);
    }

    writer.Hash(ContentHasher::Hash(writer.View()));
    if (writer.Error() != ErrorCode::None) {
        return Result<void>::Failure(writer.Error());
    }

    out = writer.TakeBytes();
    return Result<void>::Success();
}

uint64 MaxBakePreviewFileBytes() noexcept {
    using namespace BakePreviewFile_cpp;
    constexpr usize Texels = static_cast<usize>(BakeTileSize) * BakeTileSize;
    return HeaderBytes + ContentHash::Bytes + uint64{MaxBakePreviewTiles} * TileBytes(Texels, true);
}

Result<BakePreviewFile> ReadBakePreviewFile(Span<const uint8> bytes,
                                            const ContentHash& sceneRevision,
                                            Span<const BakeAllocation> allocations,
                                            Allocator& allocator) noexcept {
    using namespace BakePreviewFile_cpp;
    if (bytes.Size() < HeaderBytes + ContentHash::Bytes) {
        return FailedRead(ErrorCode::CorruptData);
    }

    const Span<const uint8> body = bytes.Slice(0, bytes.Size() - ContentHash::Bytes);
    BakeFileReader end(bytes.Slice(body.Size(), ContentHash::Bytes));
    BakeFileReader reader(body);
    const Span<const uint8> magic = reader.Raw(sizeof(BakePreviewFileMagic));
    const uint32 version = reader.U32();
    if (reader.Failed() || platform::MemoryCompare(magic.Data(), BakePreviewFileMagic,
                                                   sizeof(BakePreviewFileMagic)) != 0) {
        return FailedRead(ErrorCode::CorruptData);
    }

    if (version != BakePreviewFileFormatVersion) {
        return FailedRead(ErrorCode::Unsupported);
    }

    if (ContentHasher::Hash(body) != end.Hash()) {
        return FailedRead(ErrorCode::CorruptData);
    }

    BakePreviewFile out(allocator);
    out.sceneRevision = reader.Hash();
    out.number = reader.U32();
    const uint32 tileCount = reader.U32();
    if (reader.Failed() || out.sceneRevision != sceneRevision || tileCount == 0 ||
        tileCount > MaxBakePreviewTiles) {
        return FailedRead(ErrorCode::CorruptData);
    }

    if (!out.tiles.TryReserve(tileCount)) {
        return FailedRead(ErrorCode::OutOfMemory);
    }

    for (uint32 index = 0; index < tileCount; ++index) {
        BakePreviewTile tile(allocator);
        if (const ErrorCode error = ReadTile(reader, allocations, tile); error != ErrorCode::None) {
            return FailedRead(error);
        }

        (void)out.tiles.TryPushBack(static_cast<BakePreviewTile&&>(tile));
    }

    return reader.AtEnd() ? Result<BakePreviewFile>::Success(static_cast<BakePreviewFile&&>(out))
                          : FailedRead(ErrorCode::CorruptData);
}

} // namespace rocks::ignis
