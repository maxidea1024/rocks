#include "ClothTriangleGrid.h"

#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <DeterministicMath/DeterministicMath.h>

#include <Cloth/ClothMath.h>

namespace rocks {
namespace {

// 넓힘 여유의 비율이다(8.12절 ε = 1e-6 × (1 + 최대 좌표 절댓값)).
constexpr double ClothGridMarginScale = 1.0e-6;
// 이보다 짧은 축(가장 긴 축 대비)은 칸 하나다(평면 천의 두께 축).
constexpr double ClothGridFlatRatio = 1.0e-3;
// 축마다 칸 수 상한이다.
constexpr uint32 ClothGridMaxCellsPerAxis = 1024;
// 최근접 멈춤의 상대 여유다(float 반올림 상대 6e-8보다 크다 — 8.12절).
constexpr double ClothGridStopSlack = 1.0e-5;
// 먼 삼각형 건너뛰기의 여유 배수다(넓힌 AABB의 대각 여유 √3ε보다 크다 — 8.12절 CX2c2).
constexpr double ClothGridSkipMarginFactor = 2.0;
// 원천 좌표 크기의 이 배수보다 먼 점은 거리 하한으로 거르지 않는다(최근접점 반올림 u × |점|이
// ε를 넘는다 — 8.12절).
constexpr double ClothGridFarPointScale = 1.0e6;
// 외적 길이가 (최장 변 × 좌표 크기)의 이 배수보다 작은 sliver는 늘 본다(변 평면 판정이 반올림으로
// 모두 바깥 — 코드 7 — 이 될 수 있다, 8.12절).
constexpr double ClothGridSliverRatio = 1.0e-8;

double ClothGridComponent(const Vec3d& value, usize axis) noexcept {
    return axis == 0 ? value.x : (axis == 1 ? value.y : value.z);
}

double ClothGridMin(double a, double b) noexcept {
    return a < b ? a : b;
}

double ClothGridMax(double a, double b) noexcept {
    return a > b ? a : b;
}

double ClothGridAbs(double value) noexcept {
    return value < 0.0 ? -value : value;
}

// 점에서 상자 [minimum, maximum]까지 double 거리²다(안이면 0).
double ClothGridBoxDistanceSquared(const Vec3d& point, const Vec3d& minimum,
                                   const Vec3d& maximum) noexcept {
    const double dx = point.x < minimum.x ? minimum.x - point.x
                                          : (point.x > maximum.x ? point.x - maximum.x : 0.0);
    const double dy = point.y < minimum.y ? minimum.y - point.y
                                          : (point.y > maximum.y ? point.y - maximum.y : 0.0);
    const double dz = point.z < minimum.z ? minimum.z - point.z
                                          : (point.z > maximum.z ? point.z - maximum.z : 0.0);
    return dx * dx + dy * dy + dz * dz;
}

// Chaos TAABB::Intersects와 같은 경계 포함 판정이다(매핑의 전수 판정과 같은 식).
bool ClothGridBoxesOverlap(const Vec3d& minA, const Vec3d& maxA, const Vec3d& minB,
                           const Vec3d& maxB) noexcept {
    if (maxA.x < minB.x || minA.x > maxB.x) {
        return false;
    }

    if (maxA.y < minB.y || minA.y > maxB.y) {
        return false;
    }

    return !(maxA.z < minB.z || minA.z > maxB.z);
}

} // namespace

ClothTriangleGrid::ClothTriangleGrid(Allocator& allocator) noexcept
    : allocator_(&allocator), bounds_(allocator), cellStarts_(allocator), cellTriangles_(allocator),
      unbounded_(allocator), unboundedFlags_(allocator), blockBounds_(allocator),
      blockUnbounded_(allocator), stamps_(allocator) {
}

Result<void> ClothTriangleGrid::Build(Span<const Vec3> positions,
                                      Span<const uint32> indices) noexcept {
    positions_ = positions;
    indices_ = indices;
    triangleCount_ = 0;
    bounds_.Clear();
    cellStarts_.Clear();
    cellTriangles_.Clear();
    unbounded_.Clear();
    unboundedFlags_.Clear();
    blockBounds_.Clear();
    blockUnbounded_.Clear();
    stamps_.Clear();
    stamp_ = 0;
    const usize triangleCount = indices.Size() / 3;
    if (triangleCount == 0) {
        return Result<void>::Success();
    }

    double largest = 0.0;
    for (const Vec3& position : positions) {
        largest = ClothGridMax(largest, ClothGridAbs(position.x));
        largest = ClothGridMax(largest, ClothGridAbs(position.y));
        largest = ClothGridMax(largest, ClothGridAbs(position.z));
    }

    coordinateScale_ = 1.0 + largest;
    margin_ = ClothGridMarginScale * coordinateScale_;
    if (auto resized = bounds_.TryResize(triangleCount * 2); !resized) {
        return resized;
    }

    if (auto resized = unboundedFlags_.TryResize(triangleCount); !resized) {
        return resized;
    }

    const usize blockCount = (triangleCount + TrianglesPerBlock - 1) / TrianglesPerBlock;
    if (auto resized = blockBounds_.TryResize(blockCount * 2); !resized) {
        return resized;
    }

    if (auto resized = blockUnbounded_.TryResize(blockCount); !resized) {
        return resized;
    }

    Vec3d low(NumericLimits<double>::Max(), NumericLimits<double>::Max(),
              NumericLimits<double>::Max());
    Vec3d high(-NumericLimits<double>::Max(), -NumericLimits<double>::Max(),
               -NumericLimits<double>::Max());
    for (usize triangle = 0; triangle < triangleCount; ++triangle) {
        const Vec3d a = cloth_math::ToDouble(positions[indices[triangle * 3]]);
        const Vec3d b = cloth_math::ToDouble(positions[indices[triangle * 3 + 1]]);
        const Vec3d c = cloth_math::ToDouble(positions[indices[triangle * 3 + 2]]);
        const Vec3d minimum(ClothGridMin(ClothGridMin(a.x, b.x), c.x),
                            ClothGridMin(ClothGridMin(a.y, b.y), c.y),
                            ClothGridMin(ClothGridMin(a.z, b.z), c.z));
        const Vec3d maximum(ClothGridMax(ClothGridMax(a.x, b.x), c.x),
                            ClothGridMax(ClothGridMax(a.y, b.y), c.y),
                            ClothGridMax(ClothGridMax(a.z, b.z), c.z));
        bounds_[triangle * 2] = minimum;
        bounds_[triangle * 2 + 1] = maximum;
        unboundedFlags_[triangle] = 0;
        // 최근접점 함수의 면 평면 법선(TPlane(A, B, C))이나 변 평면을 만드는 triNormal(Cross(A − B,
        // B − C))이 0(제곱합 < UE_SMALL_NUMBER)이면 거리가 AABB와 상관없을 수 있다 — 둘 중 하나면
        // 늘 본다(8.12절, 상위집합이라 결과는 같다).
        const Vec3d faceCross = Cross(cloth_math::Sub(b, a), cloth_math::Sub(c, a));
        const Vec3d normal = cloth_math::GetSafeNormal(faceCross);
        const double edgeNormal =
            cloth_math::SizeSquared(Cross(cloth_math::Sub(a, b), cloth_math::Sub(b, c)));
        // 상대 sliver: 외적 길이 < 비율 × 최장 변 × 좌표 크기(제곱으로 비교)다.
        const double longestEdge =
            ClothGridMax(ClothGridMax(cloth_math::SizeSquared(cloth_math::Sub(b, a)),
                                      cloth_math::SizeSquared(cloth_math::Sub(c, b))),
                         cloth_math::SizeSquared(cloth_math::Sub(a, c)));
        const double sliverLimit = ClothGridSliverRatio * ClothGridSliverRatio * longestEdge *
                                   coordinateScale_ * coordinateScale_;
        if ((normal.x == 0.0 && normal.y == 0.0 && normal.z == 0.0) ||
            edgeNormal < static_cast<double>(cloth_math::SmallNumber) || edgeNormal < sliverLimit ||
            cloth_math::SizeSquared(faceCross) < sliverLimit) {
            if (auto pushed = unbounded_.TryPushBack(static_cast<uint32>(triangle)); !pushed) {
                return pushed;
            }

            unboundedFlags_[triangle] = 1;
        }

        low = Vec3d(ClothGridMin(low.x, minimum.x - margin_),
                    ClothGridMin(low.y, minimum.y - margin_),
                    ClothGridMin(low.z, minimum.z - margin_));
        high = Vec3d(ClothGridMax(high.x, maximum.x + margin_),
                     ClothGridMax(high.y, maximum.y + margin_),
                     ClothGridMax(high.z, maximum.z + margin_));
    }

    // 묶음마다 AABB 합과 늘 보는 삼각형 표지다(먼 삼각형 건너뛰기 — 8.12절 CX2c2).
    for (usize block = 0; block < blockCount; ++block) {
        const usize first = block * TrianglesPerBlock;
        const usize last =
            first + TrianglesPerBlock < triangleCount ? first + TrianglesPerBlock : triangleCount;
        Vec3d blockMin = bounds_[first * 2];
        Vec3d blockMax = bounds_[first * 2 + 1];
        uint8 hasUnbounded = 0;
        for (usize triangle = first; triangle < last; ++triangle) {
            const Vec3d& minimum = bounds_[triangle * 2];
            const Vec3d& maximum = bounds_[triangle * 2 + 1];
            blockMin =
                Vec3d(ClothGridMin(blockMin.x, minimum.x), ClothGridMin(blockMin.y, minimum.y),
                      ClothGridMin(blockMin.z, minimum.z));
            blockMax =
                Vec3d(ClothGridMax(blockMax.x, maximum.x), ClothGridMax(blockMax.y, maximum.y),
                      ClothGridMax(blockMax.z, maximum.z));
            hasUnbounded |= unboundedFlags_[triangle];
        }

        blockBounds_[block * 2] = blockMin;
        blockBounds_[block * 2 + 1] = blockMax;
        blockUnbounded_[block] = hasUnbounded;
    }

    // 칸 한 변 = (평면이 아닌 축 길이 곱 / 삼각형 수)^(1/축 수) — 칸 수가 삼각형 수쯤 된다. 가장 긴
    // 축의 ClothGridFlatRatio 미만인 축(평면 천의 두께 축)은 칸 하나다.
    const double extents[3] = {high.x - low.x, high.y - low.y, high.z - low.z};
    const double longest = ClothGridMax(ClothGridMax(extents[0], extents[1]), extents[2]);
    double product = 1.0;
    uint32 axes = 0;
    for (const double extent : extents) {
        if (extent >= longest * ClothGridFlatRatio) {
            product *= extent;
            ++axes;
        }
    }

    const double side = deterministic::Pow(product / static_cast<double>(triangleCount),
                                           1.0 / static_cast<double>(axes));
    for (usize axis = 0; axis < 3; ++axis) {
        uint32 dims = 1;
        if (extents[axis] >= longest * ClothGridFlatRatio && side > 0.0) {
            const double wanted = extents[axis] / side;
            dims = wanted >= static_cast<double>(ClothGridMaxCellsPerAxis)
                       ? ClothGridMaxCellsPerAxis
                       : static_cast<uint32>(wanted) + 1;
        }

        dims_[axis] = dims;
        cellSize_[axis] = extents[axis] / static_cast<double>(dims);
    }

    origin_ = low;
    end_ = high;
    // 칸 항목이 예산을 넘으면(큰 삼각형이 격자 대부분을 덮는 메시) 축마다 칸 수를 반으로 줄여 다시
    // 센다. 칸 하나면 항목이 삼각형 수라 끝난다. 결과는 칸 크기와 상관없이 전수와 같다(8.12절).
    uint64 budget = static_cast<uint64>(triangleCount) * EntriesPerTriangle;
    if (budget > NumericLimits<uint32>::Max()) {
        budget = NumericLimits<uint32>::Max();
    }

    uint64 entries = CountEntries();
    while (entries > budget && (dims_[0] > 1 || dims_[1] > 1 || dims_[2] > 1)) {
        for (usize axis = 0; axis < 3; ++axis) {
            dims_[axis] = (dims_[axis] + 1) / 2;
            cellSize_[axis] = extents[axis] / static_cast<double>(dims_[axis]);
        }

        entries = CountEntries();
    }

    if (entries > NumericLimits<uint32>::Max()) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    const uint64 cellCount = uint64{dims_[0]} * dims_[1] * dims_[2];
    if (auto resized = cellStarts_.TryResize(static_cast<usize>(cellCount) + 1); !resized) {
        return resized;
    }

    for (uint32& start : cellStarts_) {
        start = 0;
    }

    // 넓힌 AABB가 겹치는 칸마다 센다(시작 위치는 한 칸 뒤에 모은다).
    for (usize triangle = 0; triangle < triangleCount; ++triangle) {
        const CellRange range = InflatedRange(triangle);
        for (uint32 z = range.min[2]; z <= range.max[2]; ++z) {
            for (uint32 y = range.min[1]; y <= range.max[1]; ++y) {
                for (uint32 x = range.min[0]; x <= range.max[0]; ++x) {
                    ++cellStarts_[CellIndex(x, y, z) + 1];
                }
            }
        }
    }

    for (usize cell = 1; cell < cellStarts_.Size(); ++cell) {
        cellStarts_[cell] += cellStarts_[cell - 1];
    }

    Array<uint32> cursors(*allocator_);
    if (auto copied = cursors.TryAppend(cellStarts_.View()); !copied) {
        return copied;
    }

    if (auto resized = cellTriangles_.TryResize(static_cast<usize>(entries)); !resized) {
        return resized;
    }

    // 삼각형 번호 오름차순으로 넣어 칸 목록이 오름차순이다.
    for (usize triangle = 0; triangle < triangleCount; ++triangle) {
        const CellRange range = InflatedRange(triangle);
        for (uint32 z = range.min[2]; z <= range.max[2]; ++z) {
            for (uint32 y = range.min[1]; y <= range.max[1]; ++y) {
                for (uint32 x = range.min[0]; x <= range.max[0]; ++x) {
                    cellTriangles_[cursors[CellIndex(x, y, z)]++] = static_cast<uint32>(triangle);
                }
            }
        }
    }

    if (auto resized = stamps_.TryResize(triangleCount); !resized) {
        return resized;
    }

    for (uint32& stamp : stamps_) {
        stamp = 0;
    }

    triangleCount_ = triangleCount;
    return Result<void>::Success();
}

float ClothTriangleGrid::DistanceSquared(const Vec3d& point, usize triangle) const noexcept {
    const usize baseIndex = triangle * 3;
    const Vec3d a = cloth_math::ToDouble(positions_[indices_[baseIndex]]);
    const Vec3d b = cloth_math::ToDouble(positions_[indices_[baseIndex + 1]]);
    const Vec3d c = cloth_math::ToDouble(positions_[indices_[baseIndex + 2]]);
    const Vec3d onTriangle = cloth_math::ClosestPointOnTriangleToPoint(point, a, b, c);
    return static_cast<float>(cloth_math::SizeSquared(cloth_math::Sub(onTriangle, point)));
}

usize ClothTriangleGrid::NextPossiblyCloser(const Vec3d& point, usize from,
                                            float bound) const noexcept {
    if (!(bound > 0.0f)) {
        return triangleCount_;
    }

    // 아주 먼 점은 거리 하한을 믿지 않고 하나씩 본다(8.12절).
    if (IsFarPoint(point)) {
        return from < triangleCount_ ? from : triangleCount_;
    }

    // 넓히지 않은 AABB까지 거리가 limit 이상이면 최근접점까지 double 거리 ≥ limit − √3ε라 float
    // 거리 ≥ bound다(8.12절 CX2c2).
    const double limit = static_cast<double>(bound) * (1.0 + ClothGridStopSlack) +
                         ClothGridSkipMarginFactor * margin_;
    const double limitSquared = limit * limit;
    usize triangle = from;
    while (triangle < triangleCount_) {
        const usize block = triangle / TrianglesPerBlock;
        if (triangle % TrianglesPerBlock == 0 && blockUnbounded_[block] == 0 &&
            ClothGridBoxDistanceSquared(point, blockBounds_[block * 2],
                                        blockBounds_[block * 2 + 1]) >= limitSquared) {
            triangle += TrianglesPerBlock;
            continue;
        }

        if (unboundedFlags_[triangle] != 0 ||
            ClothGridBoxDistanceSquared(point, bounds_[triangle * 2], bounds_[triangle * 2 + 1]) <
                limitSquared) {
            return triangle;
        }

        ++triangle;
    }

    return triangleCount_;
}

usize ClothTriangleGrid::ClosestTriangle(const Vec3d& point) noexcept {
    if (triangleCount_ == 0) {
        return 0;
    }

    const uint32 stamp = NextStamp();
    const uint32 center[3] = {CellCoordinate(point.x, 0), CellCoordinate(point.y, 1),
                              CellCoordinate(point.z, 2)};
    const uint32 rings = dims_[0] > dims_[1] ? (dims_[0] > dims_[2] ? dims_[0] : dims_[2])
                                             : (dims_[1] > dims_[2] ? dims_[1] : dims_[2]);
    float best = NumericLimits<float>::Max();
    usize bestTriangle = 0;
    bool found = false;
    for (const uint32 triangle : unbounded_) {
        VisitTriangle(triangle, point, stamp, best, bestTriangle, found);
    }

    // 아주 먼 점은 고리 멈춤의 하한을 믿지 않고 모두 본다(8.12절).
    if (IsFarPoint(point)) {
        for (usize triangle = 0; triangle < triangleCount_; ++triangle) {
            VisitTriangle(static_cast<uint32>(triangle), point, stamp, best, bestTriangle, found);
        }

        return found ? bestTriangle * 3 : 0;
    }

    for (uint32 ring = 0; ring <= rings; ++ring) {
        uint32 low[3] = {};
        uint32 high[3] = {};
        for (usize axis = 0; axis < 3; ++axis) {
            low[axis] = center[axis] >= ring ? center[axis] - ring : 0;
            high[axis] = center[axis] + ring < dims_[axis] ? center[axis] + ring : dims_[axis] - 1;
        }

        // 체비셰프 거리 ring인 칸만 본다(안쪽 칸은 앞 고리에서 보았다).
        for (uint32 x = low[0]; x <= high[0]; ++x) {
            for (uint32 y = low[1]; y <= high[1]; ++y) {
                const uint32 dx = x > center[0] ? x - center[0] : center[0] - x;
                const uint32 dy = y > center[1] ? y - center[1] : center[1] - y;
                if (dx == ring || dy == ring) {
                    for (uint32 z = low[2]; z <= high[2]; ++z) {
                        VisitClosest(CellIndex(x, y, z), point, stamp, best, bestTriangle, found);
                    }

                    continue;
                }

                if (center[2] >= ring) {
                    VisitClosest(CellIndex(x, y, center[2] - ring), point, stamp, best,
                                 bestTriangle, found);
                }

                if (center[2] + ring < dims_[2]) {
                    VisitClosest(CellIndex(x, y, center[2] + ring), point, stamp, best,
                                 bestTriangle, found);
                }
            }
        }

        // 보지 않은 삼각형은 어떤 축 k에서 본 상자 밖(거리 ≥ 그 축 reach − ε)이고, 다른 축에서는
        // 격자 상자 안이다(거리 ≥ 점의 격자 상자 밖 거리). 그 하한의 k에 대한 최솟값으로
        // 멈춘다(8.12절).
        double outside[3] = {};
        double reach[3] = {};
        bool open[3] = {};
        bool covered = true;
        for (usize axis = 0; axis < 3; ++axis) {
            const double coordinate = ClothGridComponent(point, axis);
            const double origin = ClothGridComponent(origin_, axis);
            const double end = ClothGridComponent(end_, axis);
            outside[axis] = coordinate < origin ? origin - coordinate
                                                : (coordinate > end ? coordinate - end : 0.0);
            reach[axis] = NumericLimits<double>::Max();
            if (low[axis] > 0) {
                open[axis] = true;
                reach[axis] =
                    ClothGridMin(reach[axis], coordinate - (origin + low[axis] * cellSize_[axis]));
            }

            if (high[axis] + 1 < dims_[axis]) {
                open[axis] = true;
                reach[axis] = ClothGridMin(
                    reach[axis], origin + (high[axis] + 1) * cellSize_[axis] - coordinate);
            }

            covered = covered && !open[axis];
        }

        if (covered) {
            break;
        }

        double bound = NumericLimits<double>::Max();
        for (usize axis = 0; axis < 3; ++axis) {
            if (!open[axis]) {
                continue;
            }

            const double gap = ClothGridMax(reach[axis] - margin_, 0.0);
            double lower = gap * gap;
            for (usize other = 0; other < 3; ++other) {
                if (other != axis) {
                    lower += outside[other] * outside[other];
                }
            }

            bound = ClothGridMin(bound, lower);
        }

        if (found && bound > static_cast<double>(best) * (1.0 + ClothGridStopSlack)) {
            break;
        }
    }

    return found ? bestTriangle * 3 : 0;
}

Result<void> ClothTriangleGrid::GatherOverlaps(const Vec3d& boxMin, const Vec3d& boxMax,
                                               Array<int32>& out) noexcept {
    out.Clear();
    if (triangleCount_ == 0) {
        return Result<void>::Success();
    }

    const uint32 stamp = NextStamp();
    const CellRange range = RangeOf(boxMin, boxMax);
    for (uint32 z = range.min[2]; z <= range.max[2]; ++z) {
        for (uint32 y = range.min[1]; y <= range.max[1]; ++y) {
            for (uint32 x = range.min[0]; x <= range.max[0]; ++x) {
                const usize cell = CellIndex(x, y, z);
                for (uint32 at = cellStarts_[cell]; at < cellStarts_[cell + 1]; ++at) {
                    const uint32 triangle = cellTriangles_[at];
                    if (stamps_[triangle] == stamp) {
                        continue;
                    }

                    stamps_[triangle] = stamp;
                    if (ClothGridBoxesOverlap(bounds_[triangle * 2], bounds_[triangle * 2 + 1],
                                              boxMin, boxMax)) {
                        if (auto pushed = out.TryPushBack(static_cast<int32>(triangle)); !pushed) {
                            return pushed;
                        }
                    }
                }
            }
        }
    }

    algo::Sort(out.View());
    return Result<void>::Success();
}

ClothTriangleGrid::CellRange ClothTriangleGrid::InflatedRange(usize triangle) const noexcept {
    const Vec3d margin(margin_, margin_, margin_);
    return RangeOf(cloth_math::Sub(bounds_[triangle * 2], margin),
                   cloth_math::Add(bounds_[triangle * 2 + 1], margin));
}

uint64 ClothTriangleGrid::CountEntries() const noexcept {
    uint64 entries = 0;
    for (usize triangle = 0; triangle < bounds_.Size() / 2; ++triangle) {
        const CellRange range = InflatedRange(triangle);
        entries += uint64{range.max[0] - range.min[0] + 1} * (range.max[1] - range.min[1] + 1) *
                   (range.max[2] - range.min[2] + 1);
    }

    return entries;
}

uint32 ClothTriangleGrid::CellCoordinate(double value, usize axis) const noexcept {
    const double scaled = (value - ClothGridComponent(origin_, axis)) / cellSize_[axis];
    if (!(scaled > 0.0)) {
        return 0;
    }

    if (scaled >= static_cast<double>(dims_[axis])) {
        return dims_[axis] - 1;
    }

    return static_cast<uint32>(scaled);
}

ClothTriangleGrid::CellRange ClothTriangleGrid::RangeOf(const Vec3d& boxMin,
                                                        const Vec3d& boxMax) const noexcept {
    CellRange range;
    for (usize axis = 0; axis < 3; ++axis) {
        range.min[axis] = CellCoordinate(ClothGridComponent(boxMin, axis), axis);
        range.max[axis] = CellCoordinate(ClothGridComponent(boxMax, axis), axis);
    }

    return range;
}

usize ClothTriangleGrid::CellIndex(uint32 x, uint32 y, uint32 z) const noexcept {
    return (static_cast<usize>(z) * dims_[1] + y) * dims_[0] + x;
}

uint32 ClothTriangleGrid::NextStamp() noexcept {
    if (stamp_ == NumericLimits<uint32>::Max()) {
        for (uint32& value : stamps_) {
            value = 0;
        }

        stamp_ = 0;
    }

    return ++stamp_;
}

void ClothTriangleGrid::VisitClosest(usize cell, const Vec3d& point, uint32 stamp, float& best,
                                     usize& bestTriangle, bool& found) noexcept {
    for (uint32 at = cellStarts_[cell]; at < cellStarts_[cell + 1]; ++at) {
        VisitTriangle(cellTriangles_[at], point, stamp, best, bestTriangle, found);
    }
}

bool ClothTriangleGrid::IsFarPoint(const Vec3d& point) const noexcept {
    const double largest = ClothGridMax(ClothGridMax(ClothGridAbs(point.x), ClothGridAbs(point.y)),
                                        ClothGridAbs(point.z));
    return !(largest <= ClothGridFarPointScale * coordinateScale_);
}

void ClothTriangleGrid::VisitTriangle(uint32 triangle, const Vec3d& point, uint32 stamp,
                                      float& best, usize& bestTriangle, bool& found) noexcept {
    if (stamps_[triangle] == stamp) {
        return;
    }

    stamps_[triangle] = stamp;
    const float distanceSq = DistanceSquared(point, triangle);
    // 전수의 "엄격히 작을 때 바꿈"(FLT_MAX에서 시작)과 같은 (거리², 번호) 사전순 최소다.
    if (distanceSq < best || (found && distanceSq == best && triangle < bestTriangle)) {
        best = distanceSq;
        bestTriangle = triangle;
        found = true;
    }
}

} // namespace rocks
