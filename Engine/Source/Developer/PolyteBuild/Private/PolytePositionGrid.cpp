#include "PolytePositionGrid.h"

#include <DeterministicMath/DeterministicMath.h>
#include <PolyteBuild/PolyteEncode.h>
#include <Shared/PolyteLayout.h>
#include <Platform/Memory.h>

namespace rocks::polyte_build {

namespace {

namespace polyte_position_grid {

// 자동일 때의 가장 거친 정밀도(1/16 cm)와, cluster 반 대각선을 나누는 칸 수의 지수다(UE).
constexpr int32 AutoMinPrecision = 4;
constexpr int32 AutoCellsPerExtent = 7;

double PowerOfTwo(int32 exponent) noexcept {
    return platform::BitCast<double>(static_cast<uint64>(1023 + exponent) << 52);
}

int32 AutomaticPrecision(Span<const PolyteCluster> clusters) noexcept {
    double total = 0.0;
    uint32 count = 0;
    for (const PolyteCluster& cluster : clusters) {
        const Vec3d half = (Vec3d(cluster.boxMax) - Vec3d(cluster.boxMin)) * 0.5;
        const double lengthSquared = half.LengthSquared();
        if (cluster.generatingGroup == PolyteNoGroup && lengthSquared > 0.0) {
            total += deterministic::Log2(lengthSquared) * 0.5;
            ++count;
        }
    }

    const double average = count != 0 ? total / count : 0.0;
    const int32 precision =
        AutoCellsPerExtent - static_cast<int32>(deterministic::Floor(average + 0.5));
    return precision < AutoMinPrecision ? AutoMinPrecision : precision;
}

} // namespace polyte_position_grid

} // namespace

PositionGrid::PositionGrid(int32 precision) noexcept
    : precision_(precision), scale_(polyte_position_grid::PowerOfTwo(precision)),
      spacing_(static_cast<float>(polyte_position_grid::PowerOfTwo(-precision))) {
}

GridCell PositionGrid::CellOf(const Vec3& position) const noexcept {
    GridCell cell;
    cell.axis[0] = static_cast<int32>(deterministic::Floor(position.x * scale_ + 0.5));
    cell.axis[1] = static_cast<int32>(deterministic::Floor(position.y * scale_ + 0.5));
    cell.axis[2] = static_cast<int32>(deterministic::Floor(position.z * scale_ + 0.5));
    return cell;
}

bool PositionGrid::Fits(const Vec3& boxMin, const Vec3& boxMax) const noexcept {
    constexpr double Limit = 2147483000.0;
    constexpr double Range = (1u << polyte_layout::PolyteLayoutMaxPositionBits) - 1u;
    const double lows[] = {boxMin.x, boxMin.y, boxMin.z};
    const double highs[] = {boxMax.x, boxMax.y, boxMax.z};
    for (uint32 axis = 0; axis < 3; ++axis) {
        const double low = deterministic::Floor(lows[axis] * scale_ + 0.5);
        const double high = deterministic::Floor(highs[axis] * scale_ + 0.5);
        if (!(low >= -Limit && high <= Limit && high - low <= Range)) {
            return false;
        }
    }

    return true;
}

int32 FinerPrecision(float stretch) noexcept {
    return -static_cast<int32>(deterministic::Floor(-deterministic::Log2(double{stretch})));
}

Result<PositionGrid> ChoosePositionGrid(Span<const PolyteCluster> clusters, int32 requested,
                                        int32 finer) noexcept {
    int32 precision = requested == PolyteAutoPositionPrecision
                          ? polyte_position_grid::AutomaticPrecision(clusters)
                          : requested;
    // 설정이 int 끝의 값이어도 넘치지 않게 먼저 자른다.
    precision = precision < MinGridPrecision ? MinGridPrecision : precision;
    precision = precision > MaxGridPrecision ? MaxGridPrecision : precision;
    precision += finer;
    precision = precision < MinGridPrecision ? MinGridPrecision : precision;
    precision = precision > MaxGridPrecision ? MaxGridPrecision : precision;

    PositionGrid grid(precision);
    for (const PolyteCluster& cluster : clusters) {
        // voxel은 자기 칸으로 자리를 적는다.
        while (!cluster.IsVoxels() && !grid.Fits(cluster.boxMin, cluster.boxMax)) {
            if (grid.Precision() == MinGridPrecision) {
                return Result<PositionGrid>::Failure(ErrorCode::Overflow);
            }

            grid = PositionGrid(grid.Precision() - 1);
        }
    }

    return Result<PositionGrid>::Success(grid);
}

} // namespace rocks::polyte_build
