#include <IgnisCore/Estimate/BakeTexelPoints.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <IgnisCore/Estimate/BakeGeometry.h>

#include "BakeTexelRange.h"
#include "BakeTexelTriangleReader.h"

namespace rocks::ignis {

namespace BakeTexelPoints_cpp {

constexpr uint32 SubPositionCount = 4;
constexpr uint32 NoIndex = NumericLimits<uint32>::Max();
// 부분 위치다. 2 × 2 칸마다 하나씩이고 평균이 texel 중심이다.
constexpr Vec2d SubPositions[SubPositionCount] = {
    {3.0 / 8, 1.0 / 8}, {7.0 / 8, 3.0 / 8}, {1.0 / 8, 5.0 / 8}, {5.0 / 8, 7.0 / 8}};
constexpr uint8 SubPositionCoverage = BakeTexelCoverageUnits / SubPositionCount;
constexpr uint8 NearestCoverage = 1;
// texel 사각형과 겹친 넓이(texel²)가 이보다 커야 겹친 것이다. 차트가 texel 경계에 딱 맞을 때 옆
// texel이 반올림으로 켜지지 않게 한다.
constexpr double MinimumOverlapArea = 1.0 / 65536;
// 삼각형의 변에서 이보다(texel) 가까운 표본점은 안쪽으로 옮긴다. 맞닿은 두 벽의 모서리에 점이
// 놓이면 옆 벽이 거리 0에 있어, 반올림에 따라 광선이 막히거나 새어 나간다. 어느 변이 면의
// 가장자리인지 가리지 않으므로 두 삼각형이 함께 쓰는 변 가까이의 점도 옮긴다.
constexpr double EdgeInset = 1.0 / 16;
// 옮길 때 보는 상자의 반폭이다. 축에 나란한 변 위의 점은 이 반만큼 안으로 들어가고, 기울어진 변과
// 꼭짓점에서는 조금 덜 들어간다.
constexpr double InsetBoxExtent = 2.0 * EdgeInset;
// 삼각형을 반평면 넷으로 자른 다각형의 최대 꼭짓점 수다.
constexpr usize MaxClippedVertices = 7;

bool IsBefore(const Vec2d& left, const Vec2d& right) noexcept {
    return left.x != right.x ? left.x < right.x : left.y < right.y;
}

// 변의 두 끝을 늘 같은 순서로 놓고 계산한다. 변을 함께 쓰는 두 삼각형이 정확히 부호만 다른 값을
// 얻어 그 사이로 빠지는 점이 없다.
double SharedEdge(const Vec2d& from, const Vec2d& to, const Vec2d& point) noexcept {
    return IsBefore(to, from) ? -BakeTexelEdge(to, from, point) : BakeTexelEdge(from, to, point);
}

// 정규화하지 않은 무게중심 좌표다. 안쪽이면 모두 0 이상이다.
struct TriangleWeights {
    double values[3] = {};

    double Sum() const noexcept {
        return values[0] + values[1] + values[2];
    }

    bool IsInside() const noexcept {
        return values[0] >= 0.0 && values[1] >= 0.0 && values[2] >= 0.0 && Sum() > 0.0;
    }
};

TriangleWeights WeightsAt(const BakeTexelTriangle& triangle, const Vec2d& point) noexcept {
    TriangleWeights out;
    for (uint32 corner = 0; corner < 3; ++corner) {
        out.values[corner] =
            triangle.orientation * SharedEdge(triangle.corners[(corner + 1) % 3],
                                              triangle.corners[(corner + 2) % 3], point);
    }

    return out;
}

struct ClippedPolygon {
    Vec2d vertices[MaxClippedVertices];
    usize count = 0;
};

// axis(0 = x, 1 = y) 성분이 limit의 side(+1 이상, −1 이하) 쪽인 부분만 남긴다.
ClippedPolygon ClipHalfPlane(const ClippedPolygon& input, uint32 axis, double limit,
                             double side) noexcept {
    ClippedPolygon out;
    for (usize index = 0; index < input.count; ++index) {
        const Vec2d& from = input.vertices[index];
        const Vec2d& to = input.vertices[(index + 1) % input.count];
        const double fromDistance = side * ((axis == 0 ? from.x : from.y) - limit);
        const double toDistance = side * ((axis == 0 ? to.x : to.y) - limit);
        if (fromDistance >= 0.0 && out.count < MaxClippedVertices) {
            out.vertices[out.count] = from;
            ++out.count;
        }

        const bool crosses = (fromDistance >= 0.0) != (toDistance >= 0.0);
        if (crosses && out.count < MaxClippedVertices) {
            const double t = fromDistance / (fromDistance - toDistance);
            out.vertices[out.count] =
                Vec2d(from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t);
            ++out.count;
        }
    }

    return out;
}

double DoubleAreaOf(const ClippedPolygon& polygon) noexcept {
    double sum = 0.0;
    for (usize index = 2; index < polygon.count; ++index) {
        sum += BakeTexelEdge(polygon.vertices[0], polygon.vertices[index - 1],
                             polygon.vertices[index]);
    }

    return math::Abs(sum);
}

double DistanceSquaredOf(const Vec2d& left, const Vec2d& right) noexcept {
    const double x = left.x - right.x;
    const double y = left.y - right.y;
    return x * x + y * y;
}

// 선분 위에서 point와 가장 가까운 점이다.
Vec2d ClosestOnSegment(const Vec2d& from, const Vec2d& to, const Vec2d& point) noexcept {
    const double x = to.x - from.x;
    const double y = to.y - from.y;
    const double lengthSquared = x * x + y * y;
    if (!(lengthSquared > 0.0)) {
        return from;
    }

    const double along = ((point.x - from.x) * x + (point.y - from.y) * y) / lengthSquared;
    const double t = math::Min(math::Max(along, 0.0), 1.0);
    return Vec2d(from.x + x * t, from.y + y * t);
}

// 삼각형에서 두 모서리가 low와 high인 사각형 안의 부분이다.
ClippedPolygon ClipToBox(const BakeTexelTriangle& triangle, const Vec2d& low,
                         const Vec2d& high) noexcept {
    ClippedPolygon polygon;
    for (const Vec2d& corner : triangle.corners) {
        polygon.vertices[polygon.count] = corner;
        ++polygon.count;
    }

    polygon = ClipHalfPlane(polygon, 0, low.x, 1.0);
    polygon = ClipHalfPlane(polygon, 0, high.x, -1.0);
    polygon = ClipHalfPlane(polygon, 1, low.y, 1.0);
    return ClipHalfPlane(polygon, 1, high.y, -1.0);
}

bool IsNearEdge(const BakeTexelTriangle& triangle, const Vec2d& point) noexcept {
    for (uint32 corner = 0; corner < 3; ++corner) {
        const Vec2d& from = triangle.corners[corner];
        const Vec2d& to = triangle.corners[(corner + 1) % 3];
        // 변까지의 거리 × 변의 길이다.
        const double scaled = BakeTexelEdge(from, to, point);
        if (scaled * scaled < EdgeInset * EdgeInset * DistanceSquaredOf(from, to)) {
            return true;
        }
    }

    return false;
}

// 변에 가까운 점을 삼각형 안쪽으로 옮긴다. 둘레의 작은 상자와 삼각형이 겹친 부분의 무게중심이라,
// 길고 얇은 삼각형에서도 InsetBoxExtent보다 멀리 가지 않는다.
Vec2d InsetFromEdges(const BakeTexelTriangle& triangle, const Vec2d& point) noexcept {
    if (!IsNearEdge(triangle, point)) {
        return point;
    }

    const ClippedPolygon polygon =
        ClipToBox(triangle, Vec2d(point.x - InsetBoxExtent, point.y - InsetBoxExtent),
                  Vec2d(point.x + InsetBoxExtent, point.y + InsetBoxExtent));
    double areaSum = 0.0;
    Vec2d weighted;
    for (usize index = 2; index < polygon.count; ++index) {
        const Vec2d& a = polygon.vertices[0];
        const Vec2d& b = polygon.vertices[index - 1];
        const Vec2d& c = polygon.vertices[index];
        const double area = BakeTexelEdge(a, b, c);
        areaSum += area;
        // 상자 중심 기준으로 더해 자릿수를 지킨다.
        weighted.x += area * ((a.x - point.x) + (b.x - point.x) + (c.x - point.x));
        weighted.y += area * ((a.y - point.y) + (b.y - point.y) + (c.y - point.y));
    }

    if (areaSum == 0.0) {
        return point;
    }

    return Vec2d(point.x + weighted.x / (3.0 * areaSum), point.y + weighted.y / (3.0 * areaSum));
}

// 부분 위치를 하나도 덮지 못한 texel의 후보다.
struct NearestPoint {
    double distanceSquared = 0.0;
    uint32 triangle = 0;
    Vec2d point;
};

// 삼각형과 texel 사각형이 겹친 부분에서 중심과 가장 가까운 점이다. 겹치지 않으면 false다.
bool FindNearest(const BakeTexelTriangle& triangle, uint32 x, uint32 y,
                 NearestPoint& out) noexcept {
    const ClippedPolygon polygon = ClipToBox(triangle, Vec2d(x, y), Vec2d(x + 1.0, y + 1.0));
    if (polygon.count < 3 || !(DoubleAreaOf(polygon) > 2.0 * MinimumOverlapArea)) {
        return false;
    }

    const Vec2d center(x + 0.5, y + 0.5);
    if (WeightsAt(triangle, center).IsInside()) {
        out.point = center;
        out.distanceSquared = 0.0;
        return true;
    }

    out.distanceSquared = NumericLimits<double>::Max();
    for (usize index = 0; index < polygon.count; ++index) {
        const Vec2d point = ClosestOnSegment(polygon.vertices[index],
                                             polygon.vertices[(index + 1) % polygon.count], center);
        const double distance = DistanceSquaredOf(point, center);
        if (distance < out.distanceSquared) {
            out.distanceSquared = distance;
            out.point = point;
        }
    }

    return true;
}

// 할당 안 사각형 하나의 표본점을 만드는 상태다.
class TexelPointBuilder {
public:
    // triangles는 rect와 겹칠 수 있는 삼각형 번호(오름차순)다. nullptr이면 메시 전체다.
    TexelPointBuilder(const BakeMesh& mesh, const BakeInstance& instance, uint32 resolution,
                      const BakeTexelRect& rect, const Span<const uint32>* triangles,
                      Allocator& allocator) noexcept
        : mesh_(mesh), instance_(instance), reader_(mesh, instance, resolution),
          resolution_(resolution), rect_(rect), triangles_(triangles), owners_(allocator),
          nearestSlots_(allocator), nearest_(allocator), result_(allocator) {
    }

    Result<BakeTexelPoints> Build() noexcept {
        const usize texelCount = rect_.TexelCount();
        if (!owners_.TryResize(texelCount * SubPositionCount) ||
            !nearestSlots_.TryResize(texelCount)) {
            return Result<BakeTexelPoints>::Failure(ErrorCode::OutOfMemory);
        }

        for (uint32& owner : owners_) {
            owner = NoIndex;
        }

        for (uint32& slot : nearestSlots_) {
            slot = NoIndex;
        }

        const usize candidateCount =
            triangles_ != nullptr ? triangles_->Size() : reader_.TriangleCount();
        for (usize index = 0; index < candidateCount; ++index) {
            RasterizeSubPositions(CandidateAt(index));
        }

        for (usize index = 0; index < candidateCount; ++index) {
            if (auto found = CollectNearest(CandidateAt(index)); !found) {
                return Result<BakeTexelPoints>::Failure(found.Error());
            }
        }

        if (auto emitted = EmitPoints(texelCount); !emitted) {
            return Result<BakeTexelPoints>::Failure(emitted.Error());
        }

        return Result<BakeTexelPoints>::Success(static_cast<BakeTexelPoints&&>(result_));
    }

private:
    uint32 CandidateAt(usize index) const noexcept {
        return triangles_ != nullptr ? (*triangles_)[index] : static_cast<uint32>(index);
    }

    static Vec2d SubPositionOf(uint32 x, uint32 y, uint32 sub) noexcept {
        return Vec2d(x + SubPositions[sub].x, y + SubPositions[sub].y);
    }

    usize TexelOf(uint32 x, uint32 y) const noexcept {
        return static_cast<usize>(y - rect_.y) * rect_.width + (x - rect_.x);
    }

    // 삼각형 상자와 만들 사각형이 겹친 범위다.
    BakeTexelRange RangeInRect(const BakeTexelTriangle& triangle) const noexcept {
        BakeTexelRange out = BakeTexelRangeOf(triangle, resolution_);
        out.minX = math::Max(out.minX, rect_.x);
        out.minY = math::Max(out.minY, rect_.y);
        out.endX = math::Min(out.endX, rect_.EndX());
        out.endY = math::Min(out.endY, rect_.EndY());
        return out;
    }

    // 삼각형을 번호 순서로 부르므로 먼저 적은 번호가 가장 작다.
    void RasterizeSubPositions(uint32 triangle) noexcept {
        BakeTexelTriangle texels;
        if (!reader_.Read(triangle, texels)) {
            return;
        }

        const BakeTexelRange range = RangeInRect(texels);
        for (uint32 y = range.minY; y < range.endY; ++y) {
            for (uint32 x = range.minX; x < range.endX; ++x) {
                const usize first = TexelOf(x, y) * SubPositionCount;
                for (uint32 sub = 0; sub < SubPositionCount; ++sub) {
                    uint32& owner = owners_[first + sub];
                    if (owner == NoIndex &&
                        WeightsAt(texels, SubPositionOf(x, y, sub)).IsInside()) {
                        owner = triangle;
                    }
                }
            }
        }
    }

    bool HasSubPosition(usize texel) const noexcept {
        for (uint32 sub = 0; sub < SubPositionCount; ++sub) {
            if (owners_[texel * SubPositionCount + sub] != NoIndex) {
                return true;
            }
        }

        return false;
    }

    Result<void> CollectNearest(uint32 triangle) noexcept {
        BakeTexelTriangle texels;
        if (!reader_.Read(triangle, texels)) {
            return Result<void>::Success();
        }

        const BakeTexelRange range = RangeInRect(texels);
        for (uint32 y = range.minY; y < range.endY; ++y) {
            for (uint32 x = range.minX; x < range.endX; ++x) {
                const usize texel = TexelOf(x, y);
                NearestPoint candidate;
                candidate.triangle = triangle;
                if (HasSubPosition(texel) || !FindNearest(texels, x, y, candidate)) {
                    continue;
                }

                uint32& slot = nearestSlots_[texel];
                if (slot == NoIndex) {
                    if (!nearest_.TryPushBack(candidate)) {
                        return Result<void>::Failure(ErrorCode::OutOfMemory);
                    }

                    slot = static_cast<uint32>(nearest_.Size() - 1);
                } else if (candidate.distanceSquared < nearest_[slot].distanceSquared) {
                    nearest_[slot] = candidate;
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> EmitPoints(usize texelCount) noexcept {
        result_.rect = rect_;
        if (!result_.firstPoint.TryResize(texelCount + 1) ||
            !result_.coverage.TryResize(texelCount)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize texel = 0; texel < texelCount; ++texel) {
            const uint32 x = rect_.x + static_cast<uint32>(texel % rect_.width);
            const uint32 y = rect_.y + static_cast<uint32>(texel / rect_.width);
            for (uint32 sub = 0; sub < SubPositionCount; ++sub) {
                const uint32 owner = owners_[texel * SubPositionCount + sub];
                if (owner == NoIndex) {
                    continue;
                }

                if (!result_.points.TryPushBack(MakePoint(owner, SubPositionOf(x, y, sub)))) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                result_.coverage[texel] =
                    static_cast<uint8>(result_.coverage[texel] + SubPositionCoverage);
            }

            if (const uint32 slot = nearestSlots_[texel]; slot != NoIndex) {
                const NearestPoint& found = nearest_[slot];
                if (!result_.points.TryPushBack(MakePoint(found.triangle, found.point))) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                result_.coverage[texel] = NearestCoverage;
            }

            result_.firstPoint[texel + 1] = static_cast<uint32>(result_.points.Size());
        }

        return Result<void>::Success();
    }

    BakeTexelPoint MakePoint(uint32 triangle, const Vec2d& at) const noexcept {
        BakeTexelTriangle texels;
        (void)reader_.Read(triangle, texels);
        TriangleWeights weights = WeightsAt(texels, InsetFromEdges(texels, at));
        // 아주 얇은 삼각형에서는 반올림으로 조금 벗어날 수 있다.
        for (double& weight : weights.values) {
            weight = math::Max(weight, 0.0);
        }

        const double sum = weights.Sum();
        BakeTexelPoint out;
        out.triangle = triangle;
        out.weightB = sum > 0.0 ? static_cast<float>(weights.values[1] / sum) : 0.0f;
        out.weightC = sum > 0.0 ? static_cast<float>(weights.values[2] / sum) : 0.0f;
        out.position =
            BlendBakeTriangle(reader_.WorldCorner(triangle, 0), reader_.WorldCorner(triangle, 1),
                              reader_.WorldCorner(triangle, 2), out.weightB, out.weightC);
        out.geometricNormal = Vec3(reader_.FrontOf(triangle).NormalizedOr(Vec3d::UnitZ()));
        out.shadingNormal = BakeShadingNormal(mesh_, instance_, triangle, out.weightB, out.weightC,
                                              out.geometricNormal);
        return out;
    }

    const BakeMesh& mesh_;
    const BakeInstance& instance_;
    BakeTexelTriangleReader reader_;
    uint32 resolution_;
    BakeTexelRect rect_;
    const Span<const uint32>* triangles_;
    // texel × 부분 위치마다 덮은 삼각형 번호다.
    Array<uint32> owners_;
    // texel마다 nearest_ 번호다.
    Array<uint32> nearestSlots_;
    Array<NearestPoint> nearest_;
    BakeTexelPoints result_;
};

Result<BakeTexelPoints> Build(const BakeScene& scene, uint32 allocation, const BakeTexelRect& rect,
                              const Span<const uint32>* triangles, Allocator& allocator) noexcept {
    if (allocation >= scene.allocations.Size()) {
        return Result<BakeTexelPoints>::Failure(ErrorCode::InvalidArgument);
    }

    const BakeAllocation& target = scene.allocations[allocation];
    const BakeInstance& instance = scene.instances[target.instance];
    const BakeMesh& mesh = scene.meshes[instance.mesh];
    const bool isInside = rect.x <= target.resolution && rect.y <= target.resolution &&
                          rect.width <= target.resolution - rect.x &&
                          rect.height <= target.resolution - rect.y;
    if (!isInside || rect.TexelCount() == 0 || mesh.lightmapUvs.Size() != mesh.positions.Size()) {
        return Result<BakeTexelPoints>::Failure(ErrorCode::InvalidArgument);
    }

    TexelPointBuilder builder(mesh, instance, target.resolution, rect, triangles, allocator);
    return builder.Build();
}

} // namespace BakeTexelPoints_cpp

Result<BakeTexelPoints> BuildTexelSamplePoints(const BakeScene& scene, uint32 allocation,
                                               const BakeTexelRect& rect,
                                               Allocator& allocator) noexcept {
    return BakeTexelPoints_cpp::Build(scene, allocation, rect, nullptr, allocator);
}

Result<BakeTexelPoints> BuildTexelSamplePoints(const BakeScene& scene, uint32 allocation,
                                               const BakeTexelRect& rect,
                                               Span<const uint32> triangles,
                                               Allocator& allocator) noexcept {
    return BakeTexelPoints_cpp::Build(scene, allocation, rect, &triangles, allocator);
}

} // namespace rocks::ignis
