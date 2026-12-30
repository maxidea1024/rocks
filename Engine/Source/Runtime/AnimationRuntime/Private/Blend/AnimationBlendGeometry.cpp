#include "AnimationBlendGeometry.h"

#include <Core/Algorithms.h>
#include <Core/Assert.h>

namespace rocks::animation_blend_detail {
namespace animation_blend_geometry {

// 삼각형의 변을 이만큼 벗어나도 안으로 본다(범위로 나눈 좌표). double의 반올림보다 조금 큰 값이라
// 이웃한 두 삼각형이 서로를 가리키며 돌지 않는다. UE는 거리를 float로 재므로 0.0001인데, 그러면
// 얇은 삼각형의 뾰족한 끝을 한참 지난 점도 세 변에 모두 가까워 안으로 보인다.
constexpr double EdgeTolerance = 1.0e-12;

constexpr uint32 VertexCount = AnimationBlendTriangle::VertexCount;

uint32 NextVertex(uint32 vertex) noexcept {
    return (vertex + 1) % VertexCount;
}

// point가 가장 많이 벗어난 변이다. 모두 허용 오차 안이면 VertexCount다.
uint32 FindOuterEdge(const AnimationBlendLayout& layout, const AnimationBlendTriangle& triangle,
                     Vec2d point) noexcept {
    double largest = EdgeTolerance;
    uint32 found = VertexCount;
    for (uint32 edge = 0; edge < VertexCount; ++edge) {
        const double distance =
            Dot(point - layout.positions[triangle.samples[edge]], triangle.normals[edge]);
        if (distance > largest) {
            largest = distance;
            found = edge;
        }
    }

    return found;
}

// point가 들어 있는 삼각형을 triangle에 넣고 참이다. 어느 삼각형에도 없으면 거짓이다.
bool FindTriangle(const AnimationBlendLayout& layout, Vec2d point, uint32& triangle) noexcept {
    const uint32 count = static_cast<uint32>(layout.triangles.Size());
    if (triangle >= count) {
        triangle = count / 2;
    }

    for (uint32 step = 0; step < count; ++step) {
        const AnimationBlendTriangle& current = layout.triangles[triangle];
        const uint32 edge = FindOuterEdge(layout, current, point);
        if (edge == VertexCount) {
            return true;
        }

        // 덮는 영역이 볼록하므로 둘레의 변 밖이면 영역 밖이다.
        if (current.neighbors[edge] == NoAnimationBlendTriangle) {
            return false;
        }

        triangle = current.neighbors[edge];
    }

    // 표본이 아주 촘촘하면 외접원 판정이 뒤집을 변을 가리지 못해 옮겨 가기가 돌 수 있다. 모두 본다.
    for (uint32 index = 0; index < count; ++index) {
        if (FindOuterEdge(layout, layout.triangles[index], point) == VertexCount) {
            triangle = index;
            return true;
        }
    }

    return false;
}

BlendedSamples BlendOnEdge(const AnimationBlendTriangle& triangle, uint32 edge,
                           double fraction) noexcept {
    BlendedSamples out;
    out.Add(triangle.samples[edge], 1.0 - fraction);
    out.Add(triangle.samples[NextVertex(edge)], fraction);
    return out;
}

// 삼각형 안이면 무게중심 좌표로, 허용 오차만큼 벗어났으면 가장 가까운 변의 점에서 섞는다. 얇은
// 삼각형에서는 반올림만큼 벗어나도 무게중심 좌표가 크게 바뀌므로 잘라 쓰지 않는다.
BlendedSamples BlendInTriangle(const AnimationBlendLayout& layout,
                               const AnimationBlendTriangle& triangle, Vec2d point) noexcept {
    double areas[VertexCount];
    double total = 0.0;
    bool inside = true;
    for (uint32 vertex = 0; vertex < VertexCount; ++vertex) {
        const Vec2d start = layout.positions[triangle.samples[NextVertex(vertex)]];
        const Vec2d end = layout.positions[triangle.samples[NextVertex(NextVertex(vertex))]];
        areas[vertex] = Cross(end - start, point - start);
        total += areas[vertex];
        inside = inside && areas[vertex] >= 0.0;
    }

    if (inside && total > 0.0) {
        BlendedSamples out;
        for (uint32 vertex = 0; vertex < VertexCount; ++vertex) {
            out.Add(triangle.samples[vertex], areas[vertex] / total);
        }

        return out;
    }

    ClosestSegment closest(point, Vec2d::One());
    for (uint32 edge = 0; edge < VertexCount; ++edge) {
        closest.Test(edge, layout.positions[triangle.samples[edge]],
                     layout.positions[triangle.samples[NextVertex(edge)]]);
    }

    return BlendOnEdge(triangle, closest.Id(), closest.Fraction());
}

} // namespace animation_blend_geometry

void ClosestSegment::Test(uint32 id, Vec2d start, Vec2d end) noexcept {
    const Vec2d segment = (end - start) * scale_;
    const Vec2d toPoint = (point_ - start) * scale_;
    const double lengthSquared = Dot(segment, segment);
    const double fraction =
        lengthSquared > 0.0 ? math::Clamp(Dot(toPoint, segment) / lengthSquared, 0.0, 1.0) : 0.0;
    const Vec2d offset = toPoint - segment * fraction;
    const double distance = Dot(offset, offset);
    if (distance < distance_) {
        distance_ = distance;
        fraction_ = fraction;
        id_ = id;
    }
}

BlendedSamples BlendOnLine(const AnimationBlendLayout& layout, double offset) noexcept {
    ROCKS_ASSERT(!layout.line.IsEmpty());
    BlendedSamples out;
    const usize after = algo::LowerBound(layout.line.View(), offset,
                                         [](const AnimationBlendLayout::LinePoint& point,
                                            double key) noexcept { return point.offset < key; });
    if (after == 0 || after == layout.line.Size()) {
        out.Add(layout.line[after == 0 ? 0 : after - 1].sample, 1.0);
        return out;
    }

    // before.offset < offset ≤ next.offset이라 폭이 0보다 크다.
    const AnimationBlendLayout::LinePoint& before = layout.line[after - 1];
    const AnimationBlendLayout::LinePoint& next = layout.line[after];
    const double fraction = (offset - before.offset) / (next.offset - before.offset);
    out.Add(before.sample, 1.0 - fraction);
    out.Add(next.sample, fraction);
    return out;
}

BlendedSamples BlendInTriangles(const AnimationBlendLayout& layout, Vec2d point, Vec2d outsideScale,
                                uint32& triangle) noexcept {
    using namespace animation_blend_geometry;
    ROCKS_ASSERT(!layout.triangles.IsEmpty() && !layout.perimeter.IsEmpty());
    if (FindTriangle(layout, point, triangle)) {
        return BlendInTriangle(layout, layout.triangles[triangle], point);
    }

    ClosestSegment closest(point, outsideScale);
    for (uint32 index = 0; index < layout.perimeter.Size(); ++index) {
        const AnimationBlendLayout::PerimeterEdge& edge = layout.perimeter[index];
        const AnimationBlendTriangle& owner = layout.triangles[edge.triangle];
        closest.Test(index, layout.positions[owner.samples[edge.edge]],
                     layout.positions[owner.samples[NextVertex(edge.edge)]]);
    }

    const AnimationBlendLayout::PerimeterEdge& edge = layout.perimeter[closest.Id()];
    return BlendOnEdge(layout.triangles[edge.triangle], edge.edge, closest.Fraction());
}

} // namespace rocks::animation_blend_detail
