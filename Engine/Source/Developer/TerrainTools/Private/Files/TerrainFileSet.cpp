// 한 장이 되는 파일들(Docs/Design/Terrain 7.9.5절).
#include <TerrainTools/Files/TerrainFileSet.h>

#include <Core/AtomicFileReplacement.h>
#include <Core/Error.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <Localization/Loc.h>
#include <Platform/File.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainEncodedFile.h>
#include <TerrainTools/Files/TerrainFileFormat.h>
#include <TerrainTools/Files/TerrainFileMessages.h>
#include <TerrainTools/Files/TerrainFileTiles.h>

namespace rocks {

namespace {

constexpr TextLiteral FileTileSizeText =
    Loc("TerrainTools.File.TileSize", "\"{File}\" does not have the same size as the other tiles.");

// 임시 파일에 쓴 파일 하나다.
struct StagedTerrainFile {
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
bool IsTerrainFileSkipped(platform::FileSystem& files, const TerrainEncodedFile& encoded) noexcept {
    if (!encoded.onlyIfExists) {
        return false;
    }

    const StringView path = encoded.path.View();
    platform::FileInfo info;
    return files.Stat(path.Data(), path.ByteCount(), info).code == platform::FileCode::NotFound;
}

// encoded를 임시 파일에 쓴다. 원래 파일은 replacement를 Commit할 때 바뀐다.
TerrainFileReport StageTerrainFile(const TerrainEncodedFile& encoded,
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

TerrainFileSet::TerrainFileSet() noexcept
    : tiles_(TerrainAllocator()), watched_(TerrainAllocator()), tileSizes_(TerrainAllocator()),
      sizes_(TerrainAllocator()) {
}

TerrainFileReport TerrainFileSet::Write(platform::FileSystem& files,
                                        Span<const TerrainEncodedFile> encoded) noexcept {
    TerrainFileReport report;
    // 모두 임시 파일에 다 쓴 뒤에 바꾼다. 쓰다가 실패하면 원래 파일들이 그대로 짝이 맞는다.
    Array<StagedTerrainFile> staged(TerrainAllocator());
    for (usize index = 0; index < encoded.Size() && !report.IsError(); ++index) {
        if (IsTerrainFileSkipped(files, encoded[index])) {
            continue;
        }

        auto replacement = UniquePtr<AtomicFileReplacement>::TryMake(TerrainAllocator(), files,
                                                                     TerrainAllocator());
        if (!replacement) {
            return TerrainFileMessages::OutOfMemory();
        }

        report.Merge(StageTerrainFile(encoded[index], *replacement.Value()));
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

TerrainFileReport TerrainFileSet::Open(platform::FileSystem& files, StringView path,
                                       const TerrainFileFormat& format, bool flipY) noexcept {
    Close();
    TerrainFileReport report = TerrainFileTiles::Find(files, path, flipY, tiles_, tileCount_);
    if (!report.IsError()) {
        // 읽기 전에 적는다. 읽는 도중에 바뀐 파일도 바뀐 것으로 본다.
        report.Merge(Watch(files, format));
    }

    if (!report.IsError()) {
        report.Merge(ReadSizes(files, path, format));
    }

    if (report.IsError()) {
        Close();
    }

    return report;
}

void TerrainFileSet::Close() noexcept {
    tiles_.Clear();
    watched_.Clear();
    tileCount_ = {};
    tileSizes_.Clear();
    sizes_.Clear();
}

TerrainFileSet::WatchedFile TerrainFileSet::WatchedFile::Look(platform::FileSystem& files,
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

TerrainFileReport TerrainFileSet::Watch(platform::FileSystem& files,
                                        const TerrainFileFormat& format) noexcept {
    // 없는 파일은 크기를 읽을 때 형식이 까닭과 함께 알린다.
    const auto add = [&](StringView path) noexcept {
        WatchedFile seen = WatchedFile::Look(files, path);
        return seen.path.TryAssign(path) && watched_.TryPushBack(Move(seen));
    };
    Array<String> companions(TerrainAllocator());
    for (const TerrainFileTile& tile : tiles_) {
        const StringView tilePath = tile.path.View();
        if (!add(tilePath) || !format.Companions(tilePath, companions)) {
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

bool TerrainFileSet::HasChanged(platform::FileSystem& files) const noexcept {
    for (const WatchedFile& then : watched_) {
        const WatchedFile now = WatchedFile::Look(files, then.path.View());
        if (now.exists != then.exists || now.bytes != then.bytes ||
            now.modifiedTicks != then.modifiedTicks) {
            return true;
        }
    }

    return watched_.IsEmpty();
}

TerrainFileReport TerrainFileSet::ReadSizes(platform::FileSystem& files, StringView path,
                                            const TerrainFileFormat& format) noexcept {
    TerrainFileReport report;
    Array<TerrainFileSize> sizes(TerrainAllocator());
    for (usize index = 0; index < tiles_.Size(); ++index) {
        const StringView tilePath = tiles_[index].path.View();
        Array<TerrainFileSize>& into = index == 0 ? tileSizes_ : sizes;
        report.Merge(format.ReadSizes(files, tilePath, into));
        if (report.IsError()) {
            return report;
        }

        // 너비와 높이 가운데 하나만 달라도 붙일 수 없다.
        if (index > 0 && !HaveSameSizes(tileSizes_.View(), sizes.View())) {
            return TerrainFileReport::Error(
                ErrorCode::InvalidArgument,
                FileTileSizeText.Format({{"File", TerrainFileMessages::FileName(tilePath)}}));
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

} // namespace rocks
