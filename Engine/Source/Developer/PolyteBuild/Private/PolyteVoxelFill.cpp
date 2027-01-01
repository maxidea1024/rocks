#include "PolyteVoxelFill.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <DeterministicMath/DeterministicMath.h>

namespace rocks::polyte_build {

namespace {

namespace polyte_voxel_fill {

// 크기가 다른 두 격자의 면이 만날 때 반올림이 옆 칸을 넣지 않게 하는 여유다(칸 크기의 비율).
constexpr double TouchMargin = 1.0e-6;

int32 CellOf(double value) noexcept {
    return static_cast<int32>(deterministic::Floor(value));
}

double At(const Vec3d& vector, uint32 axis) noexcept {
    return axis == 0 ? vector.x : axis == 1 ? vector.y : vector.z;
}

struct Interval {
    double low = 0.0;
    double high = 0.0;
    bool empty = true;

    void Add(double value) noexcept {
        low = empty ? value : math::Min(low, value);
        high = empty ? value : math::Max(high, value);
        empty = false;
    }
};

// 칸 크기를 1로 한 좌표의 삼각형이다.
struct GridTriangle {
    Vec3d corners[3];
    Vec3d normal{};

    Interval Extent(uint32 axis) const noexcept {
        Interval interval;
        for (const Vec3d& corner : corners) {
            interval.Add(At(corner, axis));
        }

        return interval;
    }

    // row축의 [low, high] 띠 안에 있는 부분의 column축 구간이다.
    Interval Strip(uint32 column, uint32 row, double low, double high) const noexcept {
        Interval interval;
        for (uint32 index = 0; index < 3; ++index) {
            const Vec3d& from = corners[index];
            const Vec3d& to = corners[(index + 1) % 3];
            double start = At(from, row);
            double end = At(to, row);
            double startColumn = At(from, column);
            double endColumn = At(to, column);
            if (start > end) {
                const double keptRow = start;
                const double keptColumn = startColumn;
                start = end;
                startColumn = endColumn;
                end = keptRow;
                endColumn = keptColumn;
            }

            if (start > high || end < low) {
                continue;
            }

            const double length = end - start;
            const double slope = length > 0.0 ? (endColumn - startColumn) / length : 0.0;
            interval.Add(start >= low ? startColumn : startColumn + slope * (low - start));
            interval.Add(end <= high ? endColumn : startColumn + slope * (high - start));
        }

        return interval;
    }

    // 모서리와 축의 외적 아홉으로 칸과 겹치는지 본다. 상자의 세 축과 삼각형의 면은 부르는 쪽이 이미
    // 보았다.
    bool Overlaps(const VoxelCell& cell) const noexcept {
        const Vec3d center(cell.x + 0.5, cell.y + 0.5, cell.z + 0.5);
        const Vec3d local[3] = {corners[0] - center, corners[1] - center, corners[2] - center};
        for (uint32 index = 0; index < 3; ++index) {
            const Vec3d edge = local[(index + 1) % 3] - local[index];
            if (Separates(Vec3d(0.0, -edge.z, edge.y), local) ||
                Separates(Vec3d(edge.z, 0.0, -edge.x), local) ||
                Separates(Vec3d(-edge.y, edge.x, 0.0), local)) {
                return false;
            }
        }

        return true;
    }

private:
    static bool Separates(const Vec3d& axis, const Vec3d (&local)[3]) noexcept {
        const double reach = 0.5 * (math::Abs(axis.x) + math::Abs(axis.y) + math::Abs(axis.z));
        Interval interval;
        for (const Vec3d& corner : local) {
            interval.Add(Dot(axis, corner));
        }

        // 좌표가 크면 뺄셈의 반올림만큼 어긋난다. 닿은 칸을 빠뜨리지 않는 쪽으로 둔다.
        const double margin = reach * TouchMargin;
        return interval.low > reach + margin || interval.high < -reach - margin;
    }
};

} // namespace polyte_voxel_fill

} // namespace

Result<void> VoxelFill::Add(const VoxelCell& cell) noexcept {
    auto added = cells_.FindOrAdd(cell);
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

Result<void> VoxelFill::AddTriangle(const Vec3& a, const Vec3& b, const Vec3& c) noexcept {
    using namespace polyte_voxel_fill;
    GridTriangle triangle;
    triangle.corners[0] = Vec3d(a) / size_;
    triangle.corners[1] = Vec3d(b) / size_;
    triangle.corners[2] = Vec3d(c) / size_;
    triangle.normal =
        Cross(triangle.corners[1] - triangle.corners[0], triangle.corners[2] - triangle.corners[0]);
    const Vec3d facing(math::Abs(triangle.normal.x), math::Abs(triangle.normal.y),
                       math::Abs(triangle.normal.z));
    const uint32 depth = facing.x >= facing.y && facing.x >= facing.z ? 0
                         : facing.y >= facing.z                       ? 1
                                                                      : 2;
    if (!(At(facing, depth) > 0.0)) {
        return Result<void>::Success();
    }

    // 법선이 가장 크게 향한 축을 깊이로 두면 칸 하나의 기둥에서 지나는 칸이 몇 개뿐이다.
    const uint32 column = (depth + 1) % 3;
    const uint32 row = (depth + 2) % 3;
    const double depthNormal = At(triangle.normal, depth);
    const double columnSlope = -At(triangle.normal, column) / depthNormal;
    const double rowSlope = -At(triangle.normal, row) / depthNormal;
    const Vec3d& origin = triangle.corners[0];
    const Interval rows = triangle.Extent(row);
    const Interval depths = triangle.Extent(depth);
    const int32 lowDepth = CellOf(depths.low);
    const int32 highDepth = CellOf(depths.high);
    for (int32 v = CellOf(rows.low); v <= CellOf(rows.high); ++v) {
        const Interval columns = triangle.Strip(column, row, v, v + 1.0);
        if (columns.empty) {
            continue;
        }

        for (int32 u = CellOf(columns.low); u <= CellOf(columns.high); ++u) {
            // 칸 바닥의 네 모서리에서 본 평면의 깊이 범위다.
            const double middle = At(origin, depth) + columnSlope * (u + 0.5 - At(origin, column)) +
                                  rowSlope * (v + 0.5 - At(origin, row));
            const double spread =
                0.5 * (math::Abs(columnSlope) + math::Abs(rowSlope)) + TouchMargin;
            const double low = math::Clamp(middle - spread, depths.low, depths.high);
            const double high = math::Clamp(middle + spread, depths.low, depths.high);
            const int32 first = math::Max(CellOf(low), lowDepth);
            const int32 last = math::Min(CellOf(high), highDepth);
            for (int32 w = first; w <= last; ++w) {
                int32 place[3] = {};
                place[column] = u;
                place[row] = v;
                place[depth] = w;
                const VoxelCell cell{place[0], place[1], place[2]};
                if (!triangle.Overlaps(cell)) {
                    continue;
                }

                if (auto added = Add(cell); !added) {
                    return added;
                }

                if (IsFull()) {
                    return Result<void>::Success();
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<void> VoxelFill::AddCell(const VoxelCell& cell, double childSize) noexcept {
    using namespace polyte_voxel_fill;
    const double scale = childSize / size_;
    const auto low = [scale](int32 value) noexcept { return CellOf(value * scale + TouchMargin); };
    const auto high = [scale](int32 value) noexcept {
        return CellOf((value + 1.0) * scale - TouchMargin);
    };
    for (int32 z = low(cell.z); z <= high(cell.z); ++z) {
        for (int32 y = low(cell.y); y <= high(cell.y); ++y) {
            for (int32 x = low(cell.x); x <= high(cell.x); ++x) {
                if (auto added = Add(VoxelCell{x, y, z}); !added) {
                    return added;
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<void> VoxelFill::AddPlacedCell(const VoxelCell& cell, double childSize,
                                      const Placement& placement) noexcept {
    Vec3 corners[8];
    for (uint32 corner = 0; corner < 8; ++corner) {
        const Vec3d place(cell.x + ((corner & 1) != 0 ? 1.0 : 0.0),
                          cell.y + ((corner & 2) != 0 ? 1.0 : 0.0),
                          cell.z + ((corner & 4) != 0 ? 1.0 : 0.0));
        corners[corner] = Vec3(placement.Point(place * childSize));
    }

    // 면마다 네 꼭짓점이다. 두 삼각형으로 나눈다.
    constexpr uint8 Faces[6][4] = {{0, 1, 3, 2}, {4, 5, 7, 6}, {0, 1, 5, 4},
                                   {2, 3, 7, 6}, {0, 2, 6, 4}, {1, 3, 7, 5}};
    for (const auto& face : Faces) {
        for (uint32 half = 0; half < 2 && !IsFull(); ++half) {
            if (auto added =
                    AddTriangle(corners[face[0]], corners[face[half + 1]], corners[face[half + 2]]);
                !added) {
                return added;
            }
        }
    }

    return AddPoint(Vec3((Vec3d(corners[0]) + Vec3d(corners[7])) * 0.5));
}

Result<void> VoxelFill::AddPoint(const Vec3& position) noexcept {
    const Vec3d place = Vec3d(position) / size_;
    return Add(VoxelCell{polyte_voxel_fill::CellOf(place.x), polyte_voxel_fill::CellOf(place.y),
                         polyte_voxel_fill::CellOf(place.z)});
}

Result<void> VoxelFill::TakeSorted(VoxelCells& out) const noexcept {
    out.size = size_;
    out.cells.Clear();
    if (auto reserved = out.cells.TryReserve(cells_.Count()); !reserved) {
        return reserved;
    }

    cells_.ForEach([&out](const VoxelCell& cell, const uint8&) noexcept {
        (void)out.cells.TryPushBack(cell);
    });
    algo::Sort(out.cells.View());
    return Result<void>::Success();
}

} // namespace rocks::polyte_build
