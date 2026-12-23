// 가져올 높이 파일(Docs/Design/Terrain 7.9.5절 — UE FLandscapeImportHelper).
#include <TerrainTools/Files/TerrainHeightFile.h>

#include "TerrainFileMessages.h"

#include <Core/Assert.h>
#include <Core/FileError.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Platform/File.h>
#include <Platform/Memory.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainFileTiles.h>

namespace rocks {

namespace {

constexpr TextLiteral HeightUnknownFormatText =
    Loc("TerrainTools.File.UnknownFormat", "\"{File}\" is not a height file that can be imported.");
constexpr TextLiteral HeightTileSizeText =
    Loc("TerrainTools.File.TileSize", "\"{File}\" does not have the same size as the other tiles.");

bool HaveSameSizes(Span<const TerrainFileSize> left, Span<const TerrainFileSize> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

} // namespace

TerrainHeightFile::TerrainHeightFile() noexcept
    : tiles_(TerrainAllocator()), stamps_(TerrainAllocator()), tileSizes_(TerrainAllocator()),
      sizes_(TerrainAllocator()) {
}

TerrainFileReport TerrainHeightFile::Open(platform::FileSystem& files, StringView path,
                                          SharedPtr<const TerrainHeightFileFormat> format,
                                          bool flipY) noexcept {
    format_ = Move(format);
    tiles_.Clear();
    stamps_.Clear();
    tileCount_ = {};
    tileSizes_.Clear();
    sizes_.Clear();
    if (!format_) {
        return TerrainFileReport::Error(
            ErrorCode::Unsupported,
            HeightUnknownFormatText.Format({{"File", TerrainFileMessages::FileName(path)}}));
    }

    TerrainFileReport report = TerrainFileTiles::Find(files, path, flipY, tiles_, tileCount_);
    if (!report.IsError()) {
        // 읽기 전에 적는다. 읽는 도중에 바뀐 파일도 바뀐 것으로 본다.
        report.Merge(ReadStamps(files));
    }

    if (!report.IsError()) {
        report.Merge(ReadSizes(files, path));
    }

    if (report.IsError()) {
        tiles_.Clear();
        stamps_.Clear();
        tileCount_ = {};
        tileSizes_.Clear();
        sizes_.Clear();
    }

    return report;
}

TerrainFileReport TerrainHeightFile::ReadStamps(platform::FileSystem& files) noexcept {
    for (const TerrainFileTile& tile : tiles_) {
        platform::FileInfo info;
        const StringView tilePath = tile.path.View();
        if (const platform::FileStatus stated =
                files.Stat(tilePath.Data(), tilePath.ByteCount(), info);
            !stated) {
            return TerrainFileMessages::ReadFailed(tilePath, FileErrorCode(stated));
        }

        if (auto added =
                stamps_.TryPushBack({.bytes = info.size, .modifiedTicks = info.modifiedTicks});
            !added) {
            return TerrainFileMessages::OutOfMemory();
        }
    }

    return {};
}

bool TerrainHeightFile::HasChanged(platform::FileSystem& files) const noexcept {
    for (usize index = 0; index < tiles_.Size(); ++index) {
        platform::FileInfo info;
        const StringView tilePath = tiles_[index].path.View();
        if (!files.Stat(tilePath.Data(), tilePath.ByteCount(), info) ||
            info.size != stamps_[index].bytes ||
            info.modifiedTicks != stamps_[index].modifiedTicks) {
            return true;
        }
    }

    return false;
}

TerrainFileReport TerrainHeightFile::ReadSizes(platform::FileSystem& files,
                                               StringView path) noexcept {
    TerrainFileReport report;
    Array<TerrainFileSize> sizes(TerrainAllocator());
    for (usize index = 0; index < tiles_.Size(); ++index) {
        const StringView tilePath = tiles_[index].path.View();
        Array<TerrainFileSize>& into = index == 0 ? tileSizes_ : sizes;
        report.Merge(format_->ReadSizes(files, tilePath, into));
        if (report.IsError()) {
            return report;
        }

        // 너비와 높이 가운데 하나만 달라도 붙일 수 없다.
        if (index > 0 && !HaveSameSizes(tileSizes_.View(), sizes.View())) {
            return TerrainFileReport::Error(
                ErrorCode::InvalidArgument,
                HeightTileSizeText.Format({{"File", TerrainFileMessages::FileName(tilePath)}}));
        }
    }

    for (const TerrainFileSize& tile : tileSizes_) {
        // 두 인자가 모두 MaxSide(2^14) 이하라 곱이 int32에 든다.
        const TerrainFileSize whole{.width = tile.width * tileCount_.x,
                                    .height = tile.height * tileCount_.y};
        if (!whole.IsValid()) {
            return TerrainFileMessages::TooLarge(path);
        }

        if (auto added = sizes_.TryPushBack(whole); !added) {
            return TerrainFileMessages::OutOfMemory();
        }
    }

    return report;
}

TerrainFileReport TerrainHeightFile::Read(platform::FileSystem& files, usize index,
                                          Array<uint16>& heights) const noexcept {
    ROCKS_ASSERT(index < sizes_.Size());
    heights.Clear();
    const TerrainFileSize& tileSize = tileSizes_[index];
    if (!IsTiled()) {
        return format_->ReadHeights(files, tiles_[0].path.View(), tileSize, heights);
    }

    const TerrainFileSize& whole = sizes_[index];
    if (auto resized = heights.TryResize(whole.Count()); !resized) {
        return TerrainFileMessages::OutOfMemory();
    }

    TerrainFileReport report;
    Array<uint16> tileHeights(TerrainAllocator());
    const usize rowCount = static_cast<usize>(tileSize.width);
    for (const TerrainFileTile& tile : tiles_) {
        report.Merge(format_->ReadHeights(files, tile.path.View(), tileSize, tileHeights));
        if (report.IsError()) {
            heights.Clear();
            return report;
        }

        const usize left = static_cast<usize>(tile.position.x) * rowCount;
        const usize top = static_cast<usize>(tile.position.y) * static_cast<usize>(tileSize.height);
        for (usize y = 0; y < static_cast<usize>(tileSize.height); ++y) {
            platform::MemoryCopy(heights.Data() + (top + y) * static_cast<usize>(whole.width) +
                                     left,
                                 tileHeights.Data() + y * rowCount, rowCount * sizeof(uint16));
        }
    }

    return report;
}

} // namespace rocks
