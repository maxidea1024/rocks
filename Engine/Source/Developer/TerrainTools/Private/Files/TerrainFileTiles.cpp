// 타일로 나눈 지형 파일 찾기(Docs/Design/Terrain 7.9.5절 — UE FLandscapeTiledImage).
#include <TerrainTools/Files/TerrainFileTiles.h>

#include "TerrainTileName.h"

#include <Core/Algorithms.h>
#include <Core/FileRead.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <Localization/Loc.h>
#include <Platform/File.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainFileMessages.h>
#include <TerrainTools/Files/TerrainFileSize.h>

namespace rocks {

namespace {

constexpr TextLiteral TileNeedsBothAxesText =
    Loc("TerrainTools.File.TileNeedsBothAxes",
        "\"{File}\" must have both a column (<x> or <u>) and a row (<y> or <v>).",
        {.note = "Keep <x>, <u>, <y> and <v> as they are. They are typed into file names."});
constexpr TextLiteral TileNoFilesText =
    Loc("TerrainTools.File.TileNoFiles", "No file matches \"{File}\".");
constexpr TextLiteral TileMissingText =
    Loc("TerrainTools.File.TileMissing", "The tile \"{File}\" is missing.");
constexpr TextLiteral TileDuplicateText =
    Loc("TerrainTools.File.TileDuplicate", "\"{First}\" and \"{Second}\" are the same tile.");

struct TilePathParts {
    StringView directory;
    StringView name;
};

// path를 폴더와 파일 이름으로 나눈다. 폴더가 없으면 지금 폴더다.
Result<TilePathParts> SplitTilePath(StringView path) noexcept {
    const auto name = Path::FileName(path);
    if (!name) {
        return Result<TilePathParts>::Failure(name.Error());
    }

    const auto directory = Path::Directory(path);
    if (!directory) {
        return Result<TilePathParts>::Failure(directory.Error());
    }

    return Result<TilePathParts>::Success(
        {.directory = directory.Value().IsEmpty() ? StringView(".") : directory.Value(),
         .name = name.Value()});
}

StringView TileFileName(StringView path) noexcept {
    const auto name = Path::FileName(path);
    return name ? name.Value() : path;
}

// path의 폴더에서 이름에 맞는 타일을 모은다. 음수 자리는 뺀다(UE와 같다).
Result<void> CollectTiles(platform::FileSystem& files, StringView directory,
                          const TerrainTileName& name, Array<TerrainFileTile>& tiles) noexcept {
    Array<String> paths(TerrainAllocator());
    bool exists = false;
    if (auto listed = ListDirectoryFiles(files, directory, "", paths, exists); !listed) {
        return listed;
    }

    for (String& found : paths) {
        IntVec2 position;
        if (!name.Match(TileFileName(found.View()), position) || position.x < 0 || position.y < 0) {
            continue;
        }

        TerrainFileTile tile;
        tile.path = Move(found);
        tile.position = position;
        if (auto added = tiles.TryPushBack(Move(tile)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool IsTileBefore(const TerrainFileTile& left, const TerrainFileTile& right) noexcept {
    return left.position.y != right.position.y ? left.position.y < right.position.y
                                               : left.position.x < right.position.x;
}

TerrainFileReport ReportMissingTile(const TerrainTileName& name, const IntVec2& position) noexcept {
    String missing(TerrainAllocator());
    if (auto built = name.AppendName(position, missing); !built) {
        return TerrainFileMessages::OutOfMemory();
    }

    return TerrainFileReport::Error(
        ErrorCode::NotFound,
        TileMissingText.Format({{"File", TerrainFileMessages::FileName(missing.View())}}));
}

// 차례대로 놓인 tiles가 count 격자를 하나씩 채우는지 본다.
TerrainFileReport CheckTileGrid(const TerrainTileName& name, Span<const TerrainFileTile> tiles,
                                const IntVec2& count) noexcept {
    for (usize index = 0; index < tiles.Size(); ++index) {
        const TerrainFileTile& tile = tiles[index];
        if (index > 0 && tile.position == tiles[index - 1].position) {
            return TerrainFileReport::Error(
                ErrorCode::AlreadyExists,
                TileDuplicateText.Format(
                    {{"First", TerrainFileMessages::FileName(tiles[index - 1].path.View())},
                     {"Second", TerrainFileMessages::FileName(tile.path.View())}}));
        }

        const IntVec2 expected{static_cast<int32>(index) % count.x,
                               static_cast<int32>(index) / count.x};
        if (tile.position != expected) {
            return ReportMissingTile(name, expected);
        }
    }

    const int64 needed = static_cast<int64>(count.x) * count.y;
    if (static_cast<int64>(tiles.Size()) < needed) {
        return ReportMissingTile(name, {static_cast<int32>(tiles.Size()) % count.x,
                                        static_cast<int32>(tiles.Size()) / count.x});
    }

    return {};
}

} // namespace

bool TerrainFileTiles::IsPattern(StringView path) noexcept {
    return TerrainTileName::Parse(TileFileName(path)).IsPattern();
}

TerrainFileReport TerrainFileTiles::Find(platform::FileSystem& files, StringView path, bool flipY,
                                         Array<TerrainFileTile>& tiles, IntVec2& count) noexcept {
    tiles.Clear();
    count = {};
    const TerrainTileName name = TerrainTileName::Parse(TileFileName(path));
    if (!name.IsPattern()) {
        TerrainFileTile tile;
        if (!tile.path.TryAssign(path) || !tiles.TryPushBack(Move(tile))) {
            return TerrainFileMessages::OutOfMemory();
        }

        count = {1, 1};
        return {};
    }

    if (!name.HasBothAxes()) {
        return TerrainFileReport::Error(
            ErrorCode::InvalidArgument,
            TileNeedsBothAxesText.Format({{"File", TerrainFileMessages::FileName(path)}}));
    }

    const auto parts = SplitTilePath(path);
    if (!parts) {
        return TerrainFileMessages::ReadFailed(path, parts.Error());
    }

    if (auto collected = CollectTiles(files, parts.Value().directory, name, tiles); !collected) {
        tiles.Clear();
        return TerrainFileMessages::ReadFailed(path, collected.Error());
    }

    if (tiles.IsEmpty()) {
        return TerrainFileReport::Error(
            ErrorCode::NotFound,
            TileNoFilesText.Format({{"File", TerrainFileMessages::FileName(path)}}));
    }

    IntVec2 last;
    for (const TerrainFileTile& tile : tiles) {
        last.x = math::Max(last.x, tile.position.x);
        last.y = math::Max(last.y, tile.position.y);
    }

    // 타일 하나가 한 정점이어도 넘는 수다. 이름의 수만 크고 파일은 몇 개뿐일 때도 여기서 걸린다.
    if (last.x >= TerrainFileSize::MaxSide || last.y >= TerrainFileSize::MaxSide) {
        tiles.Clear();
        return TerrainFileMessages::TooLarge(path);
    }

    count = {last.x + 1, last.y + 1};
    algo::Sort(tiles.View(), &IsTileBefore);
    if (TerrainFileReport report = CheckTileGrid(name, tiles.View(), count); report.IsError()) {
        tiles.Clear();
        count = {};
        return report;
    }

    if (flipY) {
        for (TerrainFileTile& tile : tiles) {
            tile.position.y = last.y - tile.position.y;
        }

        algo::Sort(tiles.View(), &IsTileBefore);
    }

    return {};
}

Result<void> TerrainFileTiles::FindOutside(platform::FileSystem& files, StringView path,
                                           IntVec2 count, String& found) noexcept {
    found.Clear();
    const TerrainTileName name = TerrainTileName::Parse(TileFileName(path));
    if (!name.HasBothAxes()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto parts = SplitTilePath(path);
    if (!parts) {
        return Result<void>::Failure(parts.Error());
    }

    Array<TerrainFileTile> tiles(TerrainAllocator());
    if (auto collected = CollectTiles(files, parts.Value().directory, name, tiles); !collected) {
        return collected;
    }

    const TerrainFileTile* first = nullptr;
    for (const TerrainFileTile& tile : tiles) {
        const bool isOutside = tile.position.x >= count.x || tile.position.y >= count.y;
        if (isOutside && (first == nullptr || IsTileBefore(tile, *first))) {
            first = &tile;
        }
    }

    return first != nullptr ? found.TryAssign(first->path.View()) : Result<void>::Success();
}

namespace {

struct TileNumber {
    usize start = 0;
    usize end = 0;
};

// name에서 letter 바로 뒤에 오는 마지막 수를 찾는다.
bool FindTileNumber(StringView name, char letter, TileNumber& number) noexcept {
    const char* text = name.Data();
    const char upper = static_cast<char>(letter - 'a' + 'A');
    for (usize index = name.ByteCount(); index-- > 0;) {
        if (text[index] != letter && text[index] != upper) {
            continue;
        }

        usize end = index + 1;
        while (end < name.ByteCount() && text[end] >= '0' && text[end] <= '9') {
            ++end;
        }

        if (end > index + 1) {
            number = {.start = index + 1, .end = end};
            return true;
        }
    }

    return false;
}

// path 안의 두 수를 자리 표시로 바꾼다. 수의 자리는 path의 nameStart부터 센다.
Result<void> ReplaceTileNumbers(StringView path, usize nameStart, const TileNumber& column,
                                StringView columnToken, const TileNumber& row, StringView rowToken,
                                String& pattern) noexcept {
    const bool isColumnFirst = column.start < row.start;
    const TileNumber& first = isColumnFirst ? column : row;
    const TileNumber& second = isColumnFirst ? row : column;
    const char* name = path.Data() + nameStart;
    const usize nameBytes = path.ByteCount() - nameStart;
    const StringView pieces[] = {StringView(path.Data(), nameStart + first.start),
                                 isColumnFirst ? columnToken : rowToken,
                                 StringView(name + first.end, second.start - first.end),
                                 isColumnFirst ? rowToken : columnToken,
                                 StringView(name + second.end, nameBytes - second.end)};
    for (const StringView piece : pieces) {
        if (auto added = pattern.TryAppend(piece); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

struct TileNaming {
    char column = 'x';
    char row = 'y';
};

constexpr TileNaming TileNamings[] = {{'x', 'y'}, {'u', 'v'}};

} // namespace

Result<void> TerrainFileTiles::MakePattern(platform::FileSystem& files, StringView path,
                                           String& pattern) noexcept {
    pattern.Clear();
    const auto parts = SplitTilePath(path);
    if (!parts) {
        return Result<void>::Failure(parts.Error());
    }

    const auto extension = Path::Extension(path);
    if (!extension) {
        return Result<void>::Failure(extension.Error());
    }

    // 확장자의 글자는 자리가 아니다.
    const StringView name = parts.Value().name;
    const StringView base(name.Data(), name.ByteCount() - extension.Value().ByteCount());
    const usize nameStart = static_cast<usize>(name.Data() - path.Data());
    for (const TileNaming& naming : TileNamings) {
        TileNumber column;
        TileNumber row;
        if (!FindTileNumber(base, naming.column, column) ||
            !FindTileNumber(base, naming.row, row)) {
            continue;
        }

        // 먼저 0부터 센 것으로 모아 가장 작은 수를 본다.
        if (auto replaced = ReplaceTileNumbers(path, nameStart, column, "<x>", row, "<y>", pattern);
            !replaced) {
            pattern.Clear();
            return replaced;
        }

        Array<TerrainFileTile> tiles(TerrainAllocator());
        const TerrainTileName tileName = TerrainTileName::Parse(TileFileName(pattern.View()));
        if (auto collected = CollectTiles(files, parts.Value().directory, tileName, tiles);
            !collected) {
            pattern.Clear();
            return collected;
        }

        pattern.Clear();
        // 자신뿐이면 타일이 아니라 이름에 수가 든 파일이다.
        if (tiles.Size() <= 1) {
            continue;
        }

        IntVec2 first = tiles[0].position;
        for (const TerrainFileTile& tile : tiles) {
            first.x = math::Min(first.x, tile.position.x);
            first.y = math::Min(first.y, tile.position.y);
        }

        auto replaced = ReplaceTileNumbers(path, nameStart, column, first.x == 0 ? "<x>" : "<u>",
                                           row, first.y == 0 ? "<y>" : "<v>", pattern);
        if (!replaced) {
            pattern.Clear();
        }

        return replaced;
    }

    return Result<void>::Success();
}

} // namespace rocks
