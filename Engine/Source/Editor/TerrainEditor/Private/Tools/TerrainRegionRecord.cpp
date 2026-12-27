// 선택 영역 편집의 앞뒤 값(Docs/Design/Terrain 8.9.6절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainRegionRecord.h"

#include <Core/Assert.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Terrain/World/TerrainSelection.h>
#include <TerrainTools/World/TerrainComponentKeys.h>

namespace rocks {

Result<void> TerrainRegionRecord::CaptureRect(const TerrainSelection& selection, IntVec2 min,
                                              IntVec2 last) noexcept {
    const IntVec2 firstTile = selection.TileAt(min);
    const IntVec2 lastTile = selection.TileAt(last);
    for (int32 y = firstTile.y; y <= lastTile.y; ++y) {
        for (int32 x = firstTile.x; x <= lastTile.x; ++x) {
            if (auto captured = CaptureTile(selection, IntVec2(x, y)); !captured) {
                return captured;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainRegionRecord::CaptureTile(const TerrainSelection& selection,
                                              IntVec2 key) noexcept {
    ROCKS_ASSERT(selection.ComponentSizeQuads() == quads_);
    const uint64 packed = TerrainComponentKeys::Pack(key);
    if (tiles_.Contains(packed)) {
        return Result<void>::Success();
    }

    Tile tile{key, Array<float>(TerrainAllocator())};
    if (auto copied = selection.CopyTile(key, tile.values); !copied) {
        return copied;
    }

    auto added = tiles_.Insert(packed, Move(tile));
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

Result<usize> TerrainRegionRecord::Apply(TerrainSelection& selection, bool isUndone) noexcept {
    if (selection.ComponentSizeQuads() != quads_) {
        return Result<usize>::Success(0);
    }

    usize moved = 0;
    ErrorCode failed = ErrorCode::None;
    tiles_.ForEach([&](const uint64&, Tile& tile) noexcept {
        if (failed != ErrorCode::None || tile.isUndone == isUndone) {
            return;
        }

        if (auto swapped = selection.SwapTile(tile.key, tile.values); !swapped) {
            failed = swapped.Error();
            return;
        }

        tile.isUndone = isUndone;
        ++moved;
    });
    return failed == ErrorCode::None ? Result<usize>::Success(moved)
                                     : Result<usize>::Failure(failed);
}

usize TerrainRegionRecord::Bytes() const noexcept {
    usize bytes = 0;
    tiles_.ForEach([&](const uint64&, const Tile& tile) noexcept {
        bytes += sizeof(Tile) + tile.values.Size() * sizeof(float);
    });
    return bytes;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
