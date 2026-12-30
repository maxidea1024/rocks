#include "AnimationBlendGeometry.h"
#include "AnimationBlendTriangulation.h"

#include <AnimationRuntime/Blend/AnimationBlendInput.h>
#include <AnimationRuntime/Blend/AnimationBlendLayout.h>
#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Core/Move.h>

// 애니메이션 블렌드의 보간 자료 만들기다(Docs/Design/AnimationBlend 4.1, 4.2, 4.4, 4.5절).
namespace rocks {
namespace animation_blend_layout {

using namespace animation_blend_detail;

// 표본이 이 거리 안에서 한 직선에 모이면 직선으로 본다(범위로 나눈 좌표). 비스듬한 직선에 손으로
// 놓은 표본은 소수 자리를 반올림한 만큼 벗어난다. 삼각형으로 나누면 얇은 삼각형이 먼 표본끼리
// 잇는다.
constexpr double LineTolerance = 1.0e-3;
// 이웃한 표본의 간격이 직선에서 벗어난 거리의 이 배수보다 짧으면 직선으로 보지 않는다. 벗어난 것이
// 반올림인지 놓은 모양인지 가릴 수 없고, 직선 위의 자리가 겹칠 수도 있다.
constexpr double LineSpacingRatio = 10.0;

double AxisValue(Vec2d value, uint32 axis) noexcept {
    return axis == 0 ? value.x : value.y;
}

double SquaredDistance(Vec2d left, Vec2d right) noexcept {
    return Dot(left - right, left - right);
}

// 표본이 그 축에서 퍼져 있는지다.
bool IsSpread(Span<const Vec2d> positions, uint32 axis) noexcept {
    double low = AxisValue(positions[0], axis);
    double high = low;
    for (const Vec2d& position : positions) {
        low = math::Min(low, AxisValue(position, axis));
        high = math::Max(high, AxisValue(position, axis));
    }

    return high - low > AnimationBlendNormalizedTolerance;
}

Result<void> ReadPositions(Span<const AnimationBlendAxis> axes,
                           Span<const AnimationBlendSample> samples,
                           AnimationBlendLayout& out) noexcept {
    if (auto reserved = out.positions.TryReserve(samples.Size()); !reserved) {
        return reserved;
    }

    for (const AnimationBlendSample& sample : samples) {
        // 자리를 이미 잡아 실패하지 않는다.
        (void)out.positions.TryPushBack(NormalizeAnimationBlendInput(axes, Vec2d(sample.position)));
    }

    return Result<void>::Success();
}

Result<void> ReadMergedSamples(Span<const AnimationBlendSample> samples,
                               Array<uint16>& out) noexcept {
    if (auto reserved = out.TryReserve(samples.Size()); !reserved) {
        return reserved;
    }

    for (uint16 index = 0; index < samples.Size(); ++index) {
        uint16 merged = index;
        for (uint16 earlier = 0; earlier < index && samples[index].useSingleFrame; ++earlier) {
            const AnimationBlendSample& other = samples[earlier];
            if (other.useSingleFrame && other.clip == samples[index].clip &&
                other.singleFrameTime == samples[index].singleFrameTime) {
                merged = earlier;
                break;
            }
        }

        // 자리를 이미 잡아 실패하지 않는다.
        (void)out.TryPushBack(merged);
    }

    return Result<void>::Success();
}

// origin에서 step 방향으로 잰 자리의 순서로 표본을 놓는다.
Result<void> BuildLine(Vec2d origin, Vec2d step, AnimationBlendLayout& out) noexcept {
    if (auto reserved = out.line.TryReserve(out.positions.Size()); !reserved) {
        return reserved;
    }

    out.lineOrigin = origin;
    out.lineStep = step;
    for (uint16 sample = 0; sample < out.positions.Size(); ++sample) {
        AnimationBlendLayout::LinePoint point;
        point.offset = Dot(out.positions[sample] - origin, step);
        point.sample = sample;
        // 자리를 이미 잡아 실패하지 않는다.
        (void)out.line.TryPushBack(point);
    }

    out.line.Sort([](const AnimationBlendLayout::LinePoint& left,
                     const AnimationBlendLayout::LinePoint& right) noexcept {
        return left.offset < right.offset;
    });
    return Result<void>::Success();
}

// from에서 가장 먼 표본의 위치다. 거리가 같으면 y, x가 작은 쪽이다.
Vec2d FindFarthest(Span<const Vec2d> positions, Vec2d from) noexcept {
    Vec2d farthest = from;
    double distance = 0.0;
    for (const Vec2d& position : positions) {
        const double candidate = SquaredDistance(position, from);
        const bool earlier =
            position.y != farthest.y ? position.y < farthest.y : position.x < farthest.x;
        if (candidate > distance || (candidate == distance && earlier)) {
            farthest = position;
            distance = candidate;
        }
    }

    return farthest;
}

// 표본이 모두 한 직선 위에 있으면 그 직선을 만들고 참이다. 두 축에 모두 퍼져 있는 표본에만 쓴다.
Result<bool> TryBuildSlantedLine(AnimationBlendLayout& out) noexcept {
    const Span<const Vec2d> positions = out.positions.View();
    // 한 직선에 모인 점들에서는 아무 점에서 가장 먼 점이 한쪽 끝이다. 원점에서 시작해 표본의 순서가
    // 결과를 바꾸지 않게 한다.
    const Vec2d start = FindFarthest(positions, FindFarthest(positions, Vec2d::Zero()));
    const Vec2d end = FindFarthest(positions, start);
    const Vec2d direction = end - start;
    const double lengthSquared = Dot(direction, direction);
    const double length = math::Sqrt(lengthSquared);
    double deviation = 0.0;
    for (const Vec2d& position : positions) {
        deviation = math::Max(deviation, math::Abs(Cross(direction, position - start)) / length);
    }

    if (deviation > LineTolerance) {
        return Result<bool>::Success(false);
    }

    if (auto built = BuildLine(start, direction * (1.0 / lengthSquared), out); !built) {
        return Result<bool>::Failure(built.Error());
    }

    for (usize index = 1; index < out.line.Size(); ++index) {
        const double spacing = (out.line[index].offset - out.line[index - 1].offset) * length;
        if (spacing <= deviation * LineSpacingRatio) {
            out.line.Clear();
            return Result<bool>::Success(false);
        }
    }

    return Result<bool>::Success(true);
}

// 변 from → to의 바깥쪽 단위 법선이다. 삼각형은 반시계 방향이다.
Vec2d OutwardNormal(Vec2d from, Vec2d to) noexcept {
    const Vec2d edge = to - from;
    // 두 표본의 위치가 같지 않아 길이가 0이 아니다.
    const double inverse = 1.0 / math::Sqrt(Dot(edge, edge));
    return Vec2d(edge.y * inverse, -edge.x * inverse);
}

// 변 하나와 그것을 가진 삼각형이다. 이웃을 찾는 데 쓴다.
struct OwnedEdge {
    // 시작 표본 × 65536 + 끝 표본이다.
    uint32 key = 0;
    uint16 triangle = 0;
};

uint32 EdgeKey(uint16 from, uint16 to) noexcept {
    constexpr uint32 SampleBits = 16;
    return (static_cast<uint32>(from) << SampleBits) | to;
}

// 삼각형마다 이웃과 법선을 채우고 둘레의 변을 모은다.
Result<void> LinkTriangles(AnimationBlendLayout& out) noexcept {
    constexpr uint32 Count = AnimationBlendTriangle::VertexCount;
    Array<OwnedEdge> edges(out.triangles.GetAllocator());
    if (auto reserved = edges.TryReserve(out.triangles.Size() * Count); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < out.triangles.Size(); ++index) {
        const AnimationBlendTriangle& triangle = out.triangles[index];
        for (uint32 edge = 0; edge < Count; ++edge) {
            // 자리를 이미 잡아 실패하지 않는다.
            (void)edges.TryPushBack(
                OwnedEdge{EdgeKey(triangle.samples[edge], triangle.samples[(edge + 1) % Count]),
                          static_cast<uint16>(index)});
        }
    }

    const auto lessKey = [](const OwnedEdge& left, const OwnedEdge& right) noexcept {
        return left.key < right.key;
    };
    edges.Sort(lessKey);
    for (uint32 index = 0; index < out.triangles.Size(); ++index) {
        AnimationBlendTriangle& triangle = out.triangles[index];
        for (uint32 edge = 0; edge < Count; ++edge) {
            const uint16 from = triangle.samples[edge];
            const uint16 to = triangle.samples[(edge + 1) % Count];
            triangle.normals[edge] = OutwardNormal(out.positions[from], out.positions[to]);
            const OwnedEdge opposite{EdgeKey(to, from), 0};
            const usize found = algo::LowerBound(edges.View(), opposite, lessKey);
            if (found != edges.Size() && edges[found].key == opposite.key) {
                triangle.neighbors[edge] = edges[found].triangle;
                continue;
            }

            if (auto pushed = out.perimeter.TryPushBack(
                    {static_cast<uint16>(index), static_cast<uint16>(edge)});
                !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> BuildTriangles(Span<const AnimationBlendSample> samples,
                            AnimationBlendDiagonal diagonal, AnimationBlendLayout& out) noexcept {
    Allocator& allocator = out.triangles.GetAllocator();
    Array<TriangulationPoint> points(allocator);
    if (auto reserved = points.TryReserve(samples.Size()); !reserved) {
        return reserved;
    }

    for (uint16 sample = 0; sample < samples.Size(); ++sample) {
        // 자리를 이미 잡아 실패하지 않는다.
        (void)points.TryPushBack(
            TriangulationPoint{Vec2d(samples[sample].position), out.positions[sample], sample});
    }

    Array<TriangleVertices> triangles(allocator);
    if (auto done = TriangulateAnimationBlend(points.View(), diagonal, triangles); !done) {
        return done;
    }

    if (auto reserved = out.triangles.TryReserve(triangles.Size()); !reserved) {
        return reserved;
    }

    for (const TriangleVertices& source : triangles) {
        AnimationBlendTriangle triangle;
        for (uint32 vertex = 0; vertex < AnimationBlendTriangle::VertexCount; ++vertex) {
            triangle.samples[vertex] = points[source.points[vertex]].sample;
        }

        // 자리를 이미 잡아 실패하지 않는다.
        (void)out.triangles.TryPushBack(triangle);
    }

    return LinkTriangles(out);
}

// 축마다 표본이 퍼져 있는지다.
struct SpreadAxes {
    bool x = false;
    bool y = false;
};

// 표본의 배치에 맞는 직선이나 삼각형을 만든다.
Result<void> BuildShape(Span<const AnimationBlendSample> samples, SpreadAxes spread,
                        AnimationBlendDiagonal diagonal, AnimationBlendLayout& out) noexcept {
    if (!spread.x || !spread.y) {
        // 한 축에만 퍼져 있거나 표본이 하나다.
        return BuildLine(Vec2d::Zero(), spread.y ? Vec2d::UnitY() : Vec2d::UnitX(), out);
    }

    auto line = TryBuildSlantedLine(out);
    if (!line) {
        return Result<void>::Failure(line.Error());
    }

    return line.Value() ? Result<void>::Success() : BuildTriangles(samples, diagonal, out);
}

// 비스듬한 직선에서 point에 가장 가까운 곳의 표본을 섞는다. 거리는 축의 원래 단위로 잰다.
BlendedSamples BlendNearLine(const AnimationBlendLayout& layout, Vec2d point,
                             Vec2d scale) noexcept {
    ClosestSegment closest(point, scale);
    for (uint32 index = 0; index + 1 < layout.line.Size(); ++index) {
        closest.Test(index, layout.positions[layout.line[index].sample],
                     layout.positions[layout.line[index + 1].sample]);
    }

    BlendedSamples out;
    out.Add(layout.line[closest.Id()].sample, 1.0 - closest.Fraction());
    out.Add(layout.line[closest.Id() + 1].sample, closest.Fraction());
    return out;
}

AnimationBlendGridPoint MakeGridPoint(const BlendedSamples& blended) noexcept {
    AnimationBlendGridPoint out;
    for (uint32 index = 0; index < blended.count; ++index) {
        out.samples[index] = blended.samples[index];
        out.weights[index] = static_cast<float>(blended.weights[index]);
    }

    return out;
}

Result<void> BuildGrid(Span<const AnimationBlendAxis> axes, SpreadAxes spread,
                       AnimationBlendLayout& out) noexcept {
    // 축의 원래 단위로 거리를 잰다(UE와 같다).
    Vec2d scale = Vec2d::One();
    scale.x = static_cast<double>(axes[0].max) - static_cast<double>(axes[0].min);
    if (axes.Size() > 1) {
        scale.y = static_cast<double>(axes[1].max) - static_cast<double>(axes[1].min);
    }

    out.gridCounts[0] = spread.x ? axes[0].gridDivisions + 1 : 1;
    out.gridCounts[1] = spread.y ? axes[1].gridDivisions + 1 : 1;
    if (auto reserved = out.grid.TryReserve(static_cast<usize>(out.gridCounts[0]) *
                                            static_cast<usize>(out.gridCounts[1]));
        !reserved) {
        return reserved;
    }

    const auto coordinate = [&out](uint32 axis, uint32 index) noexcept {
        return out.gridCounts[axis] > 1
                   ? static_cast<double>(index) / static_cast<double>(out.gridCounts[axis] - 1)
                   : 0.0;
    };
    uint32 triangle = 0;
    for (uint32 y = 0; y < out.gridCounts[1]; ++y) {
        for (uint32 x = 0; x < out.gridCounts[0]; ++x) {
            const Vec2d point(coordinate(0, x), coordinate(1, y));
            BlendedSamples blended;
            if (!out.triangles.IsEmpty()) {
                blended = BlendInTriangles(out, point, scale, triangle);
            } else if (spread.x && spread.y) {
                blended = BlendNearLine(out, point, scale);
            } else {
                blended = BlendOnLine(out, Dot(point - out.lineOrigin, out.lineStep));
            }

            // 자리를 이미 잡아 실패하지 않는다.
            (void)out.grid.TryPushBack(MakeGridPoint(blended));
        }
    }

    return Result<void>::Success();
}

} // namespace animation_blend_layout

Result<void> BuildAnimationBlendLayout(Span<const AnimationBlendAxis> axes,
                                       Span<const AnimationBlendSample> samples, bool useGrid,
                                       AnimationBlendDiagonal diagonal,
                                       AnimationBlendLayout& out) noexcept {
    using namespace animation_blend_layout;
    ROCKS_ASSERT(!axes.IsEmpty() && axes.Size() <= AnimationBlendMaxAxes && !samples.IsEmpty() &&
                 samples.Size() <= AnimationBlendMaxSamples);
    AnimationBlendLayout built(out.positions.GetAllocator());
    if (auto read = ReadPositions(axes, samples, built); !read) {
        return read;
    }

    if (auto read = ReadMergedSamples(samples, built.mergedSamples); !read) {
        return read;
    }

    const SpreadAxes spread{IsSpread(built.positions.View(), 0),
                            IsSpread(built.positions.View(), 1)};
    if (auto shaped = BuildShape(samples, spread, diagonal, built); !shaped) {
        return shaped;
    }

    if (useGrid) {
        if (auto gridded = BuildGrid(axes, spread, built); !gridded) {
            return gridded;
        }
    }

    out = Move(built);
    return Result<void>::Success();
}

} // namespace rocks
