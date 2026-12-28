// 붓 값(Docs/Design/Terrain 8.9.2절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Terrain/World/TerrainSelection.h>
#include <TerrainTools/Brush/TerrainBrushValues.h>

namespace rocks {

Result<void> TerrainBrushValues::Reset(const IntRect& rect) noexcept {
    values.Clear();
    bounds = IntRect{};
    if (rect.IsEmpty()) {
        return Result<void>::Success();
    }

    // TryResize는 새 칸을 0으로 만든다.
    if (auto resized = values.TryResize(static_cast<usize>(rect.Area())); !resized) {
        return resized;
    }

    bounds = rect;
    return Result<void>::Success();
}

Result<void> TerrainBrushValues::ApplyMask(const TerrainSelection& selection,
                                           bool isInverted) noexcept {
    if (IsEmpty() || !selection.HasAnyRegion()) {
        return Result<void>::Success();
    }

    Array<float> mask(TerrainAllocator());
    if (auto resized = mask.TryResize(values.Size()); !resized) {
        return resized;
    }

    const IntVec2 last(bounds.max.x - 1, bounds.max.y - 1);
    if (auto read = selection.ReadRegion(bounds.min, last, mask.View()); !read) {
        return read;
    }

    for (usize index = 0; index < values.Size(); ++index) {
        values[index] *= isInverted ? 1.0f - mask[index] : mask[index];
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
