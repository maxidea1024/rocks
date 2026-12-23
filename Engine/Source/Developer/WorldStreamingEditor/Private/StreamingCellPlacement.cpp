#include <Core/Math/MathUtility.h>
#include <LevelAssets/StreamingCellLimits.h>
#include <World/WorldSettingsValues.h>
#include <WorldStreamingEditor/StreamingCellPlacement.h>

namespace rocks {

namespace {

// double이 빠짐없이 담는 정수의 끝이다(2^53).
constexpr double MaxExactCellCoordinate = 9007199254740992.0;
// 아래 단계 셀 밖으로 나가도 되는 길이는 cellSize를 이것으로 나눈 값이다(UE InCellSize / 4 — 정수
// 나눗셈).
constexpr int32 CellOverhangDivisor = 4;

double CellSizeAt(const StreamingGrid& grid, uint32 level) noexcept {
    return static_cast<double>(grid.cellSize) * static_cast<double>(uint64{1} << level);
}

// 2D 격자는 Z를 보지 않는다.
Vec3d OriginOf(const StreamingGrid& grid) noexcept {
    return Vec3d(grid.origin.x, grid.origin.y, grid.is2D ? 0.0 : grid.origin.z);
}

bool TryCoordinate(double position, double size, int64& out) noexcept {
    const double cell = math::Floor(position / size);
    if (!math::IsFinite(cell) || math::Abs(cell) > MaxExactCellCoordinate) {
        return false;
    }

    out = static_cast<int64>(cell);
    return true;
}

bool TryPlaceAt(const StreamingGrid& grid, const Vec3d& center, uint32 level,
                StreamingCellPlacement& out) noexcept {
    const Vec3d local = center - OriginOf(grid);
    const double size = CellSizeAt(grid, level);
    out.hierarchyLevel = static_cast<uint8>(level);
    return TryCoordinate(local.x, size, out.x) && TryCoordinate(local.y, size, out.y) &&
           TryCoordinate(local.z, size, out.z);
}

// 2D 확장 앞의 칸 상자다.
Box<double> RawCellBounds(const StreamingGrid& grid,
                          const StreamingCellPlacement& placement) noexcept {
    const double size = CellSizeAt(grid, placement.hierarchyLevel);
    const Vec3d low =
        OriginOf(grid) + Vec3d(static_cast<double>(placement.x), static_cast<double>(placement.y),
                               static_cast<double>(placement.z)) *
                             size;
    return Box<double>(low, low + Vec3d(size, size, size));
}

double LargestOf(const Vec3d& value) noexcept {
    return math::Max(value.x, math::Max(value.y, value.z));
}

} // namespace

Result<StreamingCellPlacement> PlaceInStreamingGrid(const StreamingGrid& grid,
                                                    const Box<double>& bounds) noexcept {
    if (grid.cellSize <= 0 || !grid.origin.IsFinite() || !bounds.IsValid()) {
        return Result<StreamingCellPlacement>::Failure(ErrorCode::InvalidArgument);
    }

    Box<double> box = bounds;
    if (grid.is2D) {
        box.min.z = 0.0;
        box.max.z = 0.0;
    }

    // log2를 쓰지 않는다(크기가 셀 크기의 2의 거듭제곱일 때 반올림에 기대지 않게).
    const double length = LargestOf(box.Size());
    uint32 level = 0;
    while (CellSizeAt(grid, level) < length) {
        ++level;
        if (level > MaxStreamingCellLevel + 1) {
            return Result<StreamingCellPlacement>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const Vec3d center = box.Center();
    StreamingCellPlacement placement;
    if (level > 0) {
        if (!TryPlaceAt(grid, center, level - 1, placement)) {
            return Result<StreamingCellPlacement>::Failure(ErrorCode::InvalidArgument);
        }

        const Box<double> cell = RawCellBounds(grid, placement);
        const double overhang =
            math::Max(LargestOf(cell.min - box.min), LargestOf(box.max - cell.max));
        if (overhang < static_cast<double>(grid.cellSize / CellOverhangDivisor)) {
            return Result<StreamingCellPlacement>::Success(placement);
        }
    }

    if (level > MaxStreamingCellLevel || !TryPlaceAt(grid, center, level, placement)) {
        return Result<StreamingCellPlacement>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<StreamingCellPlacement>::Success(placement);
}

Box<double> StreamingCellBounds(const StreamingGrid& grid,
                                const StreamingCellPlacement& placement) noexcept {
    Box<double> bounds = RawCellBounds(grid, placement);
    if (grid.is2D) {
        bounds.min.z = -HalfWorldMax;
        bounds.max.z = HalfWorldMax;
    }

    return bounds;
}

} // namespace rocks
