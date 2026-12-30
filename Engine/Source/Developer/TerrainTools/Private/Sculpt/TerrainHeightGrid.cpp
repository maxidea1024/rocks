// 높이 격자(Docs/Design/Terrain 8.9.2절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Error.h>
#include <Terrain/TerrainHeightCodec.h>
#include <TerrainTools/Sculpt/TerrainHeightGrid.h>

namespace rocks {

bool TerrainHeightGrid::Covers(const IntRect& rect, int32 margin) const noexcept {
    const int64 wide = margin;
    return static_cast<int64>(rect.min.x) - wide >= bounds.min.x &&
           static_cast<int64>(rect.min.y) - wide >= bounds.min.y &&
           static_cast<int64>(rect.max.x) + wide <= bounds.max.x &&
           static_cast<int64>(rect.max.y) + wide <= bounds.max.y;
}

Result<void> TerrainHeightGrid::Reset(const IntRect& rect) noexcept {
    heights.Clear();
    bounds = IntRect{};
    if (rect.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto resized = heights.TryResize(static_cast<usize>(rect.Area())); !resized) {
        return resized;
    }

    for (uint16& height : heights) {
        height = TerrainHeightCodec::DefaultHeight;
    }

    bounds = rect;
    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
