// 지형을 나눠 내보낼 때의 사각형과 이름(Docs/Design/Terrain 9.8.6절).
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/World/TerrainExportTiles.h>

namespace rocks {

namespace {

constexpr usize ExportTileSuffixBytes = 32;

// file의 확장자 앞까지다. 확장자가 없으면 전체다.
Result<StringView> ExportTileStem(StringView file) noexcept {
    const auto extension = Path::Extension(file);
    if (!extension) {
        return Result<StringView>::Failure(extension.Error());
    }

    // 점까지 뺀다.
    const usize removed = extension.Value().IsEmpty() ? 0 : extension.Value().ByteCount() + 1;
    return Result<StringView>::Success(StringView(file.Data(), file.ByteCount() - removed));
}

// text의 끝이 `<mark><숫자>`이면 그 앞의 byte 수를 end에 준다.
bool RemoveExportTileNumber(StringView text, StringView mark, usize& end) noexcept {
    usize digits = end;
    while (digits > 0 && text.Data()[digits - 1] >= '0' && text.Data()[digits - 1] <= '9') {
        --digits;
    }

    const StringView before(text.Data(), digits);
    if (digits == end || !before.EndsWith(mark)) {
        return false;
    }

    end = digits - mark.ByteCount();
    return true;
}

// file의 확장자 앞에 suffix를 넣는다.
Result<void> InsertExportTileSuffix(StringView file, StringView suffix, String& path) noexcept {
    const auto stem = ExportTileStem(file);
    if (!stem) {
        return Result<void>::Failure(stem.Error());
    }

    const usize stemBytes = stem.Value().ByteCount();
    auto made = path.TryAssign(stem.Value());
    if (made) {
        made = path.TryAppend(suffix);
    }

    return made ? path.TryAppend(StringView(file.Data() + stemBytes, file.ByteCount() - stemBytes))
                : Move(made);
}

} // namespace

Result<void> TerrainExportTiles::Split(const IntRect& extent, const TerrainRegionGrid& grid,
                                       int32 componentSizeQuads,
                                       Array<TerrainExportTile>& tiles) noexcept {
    tiles.Clear();
    if (extent.IsEmpty() || componentSizeQuads < 1 ||
        !TerrainRegionGrid::IsValidSize(grid.sizeInComponents)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const IntVec2 lastVertex(extent.max.x - 1, extent.max.y - 1);
    const bool isAligned =
        extent.min.x % componentSizeQuads == 0 && extent.min.y % componentSizeQuads == 0 &&
        lastVertex.x % componentSizeQuads == 0 && lastVertex.y % componentSizeQuads == 0;
    if (!isAligned || lastVertex.x == extent.min.x || lastVertex.y == extent.min.y) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!grid.HasRegions()) {
        return tiles.TryPushBack({.position = IntVec2(), .vertices = extent});
    }

    // 끝 정점은 마지막 component의 마지막 줄이다.
    const IntVec2 first =
        grid.CellOf(IntVec2(extent.min.x / componentSizeQuads, extent.min.y / componentSizeQuads));
    const IntVec2 last = grid.CellOf(
        IntVec2(lastVertex.x / componentSizeQuads - 1, lastVertex.y / componentSizeQuads - 1));
    for (int32 y = first.y; y <= last.y; ++y) {
        for (int32 x = first.x; x <= last.x; ++x) {
            const IntVec2 low = grid.SectionBaseOf(IntVec2(x, y), componentSizeQuads);
            const IntVec2 high = grid.SectionBaseOf(IntVec2(x + 1, y + 1), componentSizeQuads);
            TerrainExportTile tile;
            tile.position = IntVec2(x - first.x, y - first.y);
            tile.vertices = IntRect(
                IntVec2(math::Max(low.x, extent.min.x), math::Max(low.y, extent.min.y)),
                IntVec2(x == last.x ? extent.max.x : high.x, y == last.y ? extent.max.y : high.y));
            if (auto added = tiles.TryPushBack(tile); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainExportTiles::MakePath(StringView file, IntVec2 position,
                                          String& path) noexcept {
    StringBuilder<ExportTileSuffixBytes> suffix(TerrainAllocator());
    if (auto written = suffix.TryAppendFormat("_x{}_y{}", position.x, position.y); !written) {
        return written;
    }

    return InsertExportTileSuffix(file, suffix.View(), path);
}

Result<void> TerrainExportTiles::MakePattern(StringView file, String& path) noexcept {
    return InsertExportTileSuffix(file, "_x<x>_y<y>", path);
}

Result<void> TerrainExportTiles::RemovePosition(StringView file, String& out) noexcept {
    // 나눌 수 없는 경로는 여는 쪽이 까닭을 알린다.
    const auto stem = ExportTileStem(file);
    if (!stem) {
        return out.TryAssign(file);
    }

    const usize stemBytes = stem.Value().ByteCount();
    usize end = stemBytes;
    const auto name = Path::BaseFileName(file);
    const bool isTile = RemoveExportTileNumber(stem.Value(), "_y", end) &&
                        RemoveExportTileNumber(stem.Value(), "_x", end);
    // 남는 이름이 없으면 자리만으로 된 이름이다.
    if (!isTile || !name || stemBytes - end >= name.Value().ByteCount()) {
        return out.TryAssign(file);
    }

    auto made = out.TryAssign(StringView(file.Data(), end));
    return made ? out.TryAppend(StringView(file.Data() + stemBytes, file.ByteCount() - stemBytes))
                : Move(made);
}

} // namespace rocks
