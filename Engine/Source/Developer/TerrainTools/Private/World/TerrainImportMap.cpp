// 높이 파일의 값을 정점에 놓기(Docs/Design/Terrain 8.9.8절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainImportMap.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainHeightCodec.h>

namespace rocks {

IntRect TerrainImportPlacement::TargetRect(const TerrainFileSize& size,
                                           const IntRect& extent) const noexcept {
    if (transform != TerrainImportTransform::Original) {
        return extent;
    }

    // 자리는 어떤 값이든 될 수 있어 넓은 정수로 더한다.
    const auto end = [](int32 first, int32 count, int32 limit) noexcept {
        return static_cast<int32>(
            math::Min(static_cast<int64>(first) + count, static_cast<int64>(limit)));
    };
    const IntRect covered(
        IntVec2(math::Max(position.x, extent.min.x), math::Max(position.y, extent.min.y)),
        IntVec2(end(position.x, size.width, extent.max.x),
                end(position.y, size.height, extent.max.y)));
    return covered.min.x < covered.max.x && covered.min.y < covered.max.y ? covered : IntRect();
}

TerrainImportMap::Tap TerrainImportMap::TapAt(const Axis& axis, int32 vertex) const noexcept {
    if (placement_.transform == TerrainImportTransform::Resample) {
        // 첫 정점과 끝 정점이 파일의 첫 값과 끝 값이다. 정수로 나누어 크기가 같으면 값이 그대로다.
        const int64 scaled = (static_cast<int64>(vertex) - axis.first) * (axis.count - 1);
        return Tap{.low = static_cast<int32>(scaled / axis.steps), .fraction = scaled % axis.steps};
    }

    const int64 offset = static_cast<int64>(vertex) - axis.position;
    const int64 held = math::Clamp(offset, int64{0}, static_cast<int64>(axis.count) - 1);
    if (held != offset && placement_.transform != TerrainImportTransform::Expand) {
        return Tap{};
    }

    return Tap{.low = static_cast<int32>(held)};
}

uint16 TerrainImportMap::ValueAt(const Tap& x, const Tap& y, int64 stepsX,
                                 int64 stepsY) const noexcept {
    if (x.low == Tap::Outside || y.low == Tap::Outside) {
        return TerrainHeightCodec::DefaultHeight;
    }

    const usize width = static_cast<usize>(image_.size.width);
    const uint16* at =
        image_.heights.Data() + static_cast<usize>(y.low) * width + static_cast<usize>(x.low);
    if (x.fraction == 0 && y.fraction == 0) {
        return *at;
    }

    // fraction이 0이 아니면 다음 값이 있다. 두 축의 칸 수가 2^14보다 작아 곱이 int64에 든다.
    const auto blend = [&](const uint16* row) noexcept {
        const int64 low = static_cast<int64>(row[0]) * (stepsX - x.fraction);
        return x.fraction == 0 ? low : low + static_cast<int64>(row[1]) * x.fraction;
    };
    int64 sum = blend(at) * (stepsY - y.fraction);
    if (y.fraction != 0) {
        sum += blend(at + width) * y.fraction;
    }

    const int64 whole = stepsX * stepsY;
    return static_cast<uint16>((sum + whole / 2) / whole);
}

Result<void> TerrainImportMap::Fill(TerrainHeightGrid& grid) const noexcept {
    const bool resamples = placement_.transform == TerrainImportTransform::Resample;
    const auto axis = [&](int32 first, int32 last, int32 position, int32 count) noexcept {
        return Axis{.first = first,
                    .position = position,
                    .count = count,
                    .steps = resamples ? static_cast<int64>(last) - 1 - first : 1};
    };
    const Axis across =
        axis(extent_.min.x, extent_.max.x, placement_.position.x, image_.size.width);
    const Axis down = axis(extent_.min.y, extent_.max.y, placement_.position.y, image_.size.height);

    Array<Tap> columns(TerrainAllocator());
    if (auto reserved = columns.TryReserve(static_cast<usize>(grid.Width())); !reserved) {
        return reserved;
    }

    for (int32 x = grid.bounds.min.x; x < grid.bounds.max.x; ++x) {
        (void)columns.TryPushBack(TapAt(across, x)); // 자리를 확보했다
    }

    usize at = 0;
    for (int32 y = grid.bounds.min.y; y < grid.bounds.max.y; ++y) {
        const Tap row = TapAt(down, y);
        for (const Tap& column : columns) {
            grid.heights[at++] = ValueAt(column, row, across.steps, down.steps);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
