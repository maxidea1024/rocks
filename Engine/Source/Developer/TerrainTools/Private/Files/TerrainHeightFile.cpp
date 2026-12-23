// 가져올 높이 파일(Docs/Design/Terrain 7.9.5절 — UE FLandscapeImportHelper).
#include <TerrainTools/Files/TerrainHeightFile.h>

#include "TerrainFileMessages.h"

#include <Core/Assert.h>
#include <Core/AtomicFileReplacement.h>
#include <Core/Error.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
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

// 임시 파일에 쓴 파일 하나다.
struct StagedHeightFile {
    const TerrainEncodedFile* encoded;
    UniquePtr<AtomicFileReplacement> replacement;
};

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

// 이미 있을 때만 쓰는 파일이 없는지다. 있는지 알 수 없으면 있는 것으로 보고 쓴다.
bool IsHeightFileSkipped(platform::FileSystem& files, const TerrainEncodedFile& encoded) noexcept {
    if (!encoded.onlyIfExists) {
        return false;
    }

    const StringView path = encoded.path.View();
    platform::FileInfo info;
    return files.Stat(path.Data(), path.ByteCount(), info).code == platform::FileCode::NotFound;
}

// encoded를 임시 파일에 쓴다. 원래 파일은 replacement를 Commit할 때 바뀐다.
TerrainFileReport StageHeightFile(const TerrainEncodedFile& encoded,
                                  AtomicFileReplacement& replacement) noexcept {
    const StringView path = encoded.path.View();

    const auto name = Path::FileName(path);
    const auto directory = Path::Directory(path);
    if (!name || !directory || name.Value().IsEmpty()) {
        return TerrainFileMessages::WriteFailed(path, ErrorCode::InvalidArgument);
    }

    // 폴더 없이 이름만 있으면 지금 폴더다.
    const bool isBare = name.Value().ByteCount() == path.ByteCount();
    const auto written = replacement.Write(isBare ? StringView(".") : directory.Value(),
                                           name.Value(), encoded.bytes.View());
    return written ? TerrainFileReport{} : TerrainFileMessages::WriteFailed(path, written.Error());
}

} // namespace

TerrainHeightFile::TerrainHeightFile() noexcept
    : tiles_(TerrainAllocator()), watched_(TerrainAllocator()), tileSizes_(TerrainAllocator()),
      sizes_(TerrainAllocator()) {
}

TerrainFileReport TerrainHeightFile::Write(platform::FileSystem& files, StringView path,
                                           const TerrainHeightFormatRef& format,
                                           const TerrainHeightImage& image) noexcept {
    if (!format) {
        return TerrainFileMessages::NotWritable(path);
    }

    if (!image.IsValid()) {
        return TerrainFileMessages::WriteFailed(path, ErrorCode::InvalidArgument);
    }

    Array<TerrainEncodedFile> encoded(TerrainAllocator());
    TerrainFileReport report =
        format->EncodeHeights(path, image.size, image.heights.View(), encoded);
    // 모두 임시 파일에 다 쓴 뒤에 바꾼다. 쓰다가 실패하면 원래 파일들이 그대로 짝이 맞는다.
    Array<StagedHeightFile> staged(TerrainAllocator());
    for (usize index = 0; index < encoded.Size() && !report.IsError(); ++index) {
        if (IsHeightFileSkipped(files, encoded[index])) {
            continue;
        }

        auto replacement = UniquePtr<AtomicFileReplacement>::TryMake(TerrainAllocator(), files,
                                                                     TerrainAllocator());
        if (!replacement) {
            return TerrainFileMessages::OutOfMemory();
        }

        report.Merge(StageHeightFile(encoded[index], *replacement.Value()));
        if (!staged.TryPushBack({&encoded[index], Move(replacement.Value())})) {
            return TerrainFileMessages::OutOfMemory();
        }
    }

    for (usize index = 0; index < staged.Size() && !report.IsError(); ++index) {
        // 디렉터리의 동기화를 확인하지 못한 것(notDurable)은 알리지 않는다. 파일은 바뀌었다.
        if (auto replaced = staged[index].replacement->Commit(); !replaced) {
            report.Merge(TerrainFileMessages::WriteFailed(staged[index].encoded->path.View(),
                                                          replaced.Error()));
        }
    }

    return report;
}

TerrainFileReport TerrainHeightFile::Open(platform::FileSystem& files, StringView path,
                                          TerrainHeightFormatRef format, bool flipY) noexcept {
    Close();
    if (!format) {
        return TerrainFileReport::Error(
            ErrorCode::Unsupported,
            HeightUnknownFormatText.Format({{"File", TerrainFileMessages::FileName(path)}}));
    }

    format_ = Move(format);
    TerrainFileReport report = TerrainFileTiles::Find(files, path, flipY, tiles_, tileCount_);
    if (!report.IsError()) {
        // 읽기 전에 적는다. 읽는 도중에 바뀐 파일도 바뀐 것으로 본다.
        report.Merge(Watch(files));
    }

    if (!report.IsError()) {
        report.Merge(ReadSizes(files, path));
    }

    if (report.IsError()) {
        Close();
    }

    return report;
}

void TerrainHeightFile::Close() noexcept {
    format_ = {};
    tiles_.Clear();
    watched_.Clear();
    tileCount_ = {};
    tileSizes_.Clear();
    sizes_.Clear();
}

TerrainHeightFile::WatchedFile TerrainHeightFile::WatchedFile::Look(platform::FileSystem& files,
                                                                    StringView path) noexcept {
    WatchedFile seen;
    platform::FileInfo info;
    if (files.Stat(path.Data(), path.ByteCount(), info)) {
        seen.exists = true;
        seen.bytes = info.size;
        seen.modifiedTicks = info.modifiedTicks;
    }

    return seen;
}

TerrainFileReport TerrainHeightFile::Watch(platform::FileSystem& files) noexcept {
    // 없는 파일은 크기를 읽을 때 형식이 까닭과 함께 알린다.
    const auto add = [&](StringView path) noexcept {
        WatchedFile seen = WatchedFile::Look(files, path);
        return seen.path.TryAssign(path) && watched_.TryPushBack(Move(seen));
    };
    Array<String> companions(TerrainAllocator());
    for (const TerrainFileTile& tile : tiles_) {
        const StringView tilePath = tile.path.View();
        if (!add(tilePath) || !format_->Companions(tilePath, companions)) {
            return TerrainFileMessages::OutOfMemory();
        }

        for (const String& companion : companions) {
            if (!add(companion.View())) {
                return TerrainFileMessages::OutOfMemory();
            }
        }
    }

    return {};
}

bool TerrainHeightFile::HasChanged(platform::FileSystem& files) const noexcept {
    for (const WatchedFile& then : watched_) {
        const WatchedFile now = WatchedFile::Look(files, then.path.View());
        if (now.exists != then.exists || now.bytes != then.bytes ||
            now.modifiedTicks != then.modifiedTicks) {
            return true;
        }
    }

    return watched_.IsEmpty();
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
    ROCKS_ASSERT(index < sizes_.Size() && format_);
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
