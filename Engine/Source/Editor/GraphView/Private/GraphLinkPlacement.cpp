#include "GraphLinkPlacement.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>

namespace rocks::editor {

namespace graph_link_placement {

Vec2 ClosestOnEdge(Vec2 from, Vec2 to, Vec2 point) noexcept {
    const Vec2 along = to - from;
    const float length = along.LengthSquared();
    const float t =
        length > 0.0f ? math::Clamp(Dot(point - from, along) / length, 0.0f, 1.0f) : 0.0f;
    return from + along * t;
}

// 상자의 네 변에서 point에 가장 가까운 점이다. 상자 안의 점도 변으로 간다(두 상자가 겹칠 때). 같은
// 거리면 위, 오른쪽, 아래, 왼쪽의 차례다.
Vec2 ClosestOnBorder(const Box2<float>& box, Vec2 point) noexcept {
    const Vec2 corners[] = {box.min, Vec2{box.max.x, box.min.y}, box.max,
                            Vec2{box.min.x, box.max.y}};
    constexpr usize CornerCount = 4;
    Vec2 best = corners[0];
    float bestDistance = 0.0f;
    for (usize index = 0; index < CornerCount; ++index) {
        const Vec2 candidate =
            ClosestOnEdge(corners[index], corners[(index + 1) % CornerCount], point);
        const float distance = DistanceSquared(candidate, point);
        if (index == 0 || distance < bestDistance) {
            best = candidate;
            bestDistance = distance;
        }
    }

    return best;
}

} // namespace graph_link_placement

GraphArrowPath ComputeGraphArrowPath(const Box2<float>& from, const Box2<float>& to) noexcept {
    using namespace graph_link_placement;
    const Vec2 middle = (from.Center() + to.Center()) * 0.5f;
    GraphArrowPath path;
    path.start = ClosestOnBorder(from, middle);
    path.end = ClosestOnBorder(to, middle);
    path.direction = (path.end - path.start).NormalizedOr(Vec2{1.0f, 0.0f});
    return path;
}

GraphArrowShape ComputeGraphArrowShape(const GraphArrowPath& path) noexcept {
    const Vec2 side = path.Normal() * GraphArrowSideOffset;
    const Vec2 inset = path.direction * GraphArrowHeadRadius;
    GraphArrowShape shape;
    shape.start = path.start + side + inset;
    shape.tip = path.end + side - inset;
    shape.lineEnd = shape.tip - inset * GraphArrowHeadOverlap;
    shape.hasLine = Dot(shape.lineEnd - shape.start, path.direction) > 0.0f;
    return shape;
}

void PlaceGraphLinks(const GraphArrowPath& path, Span<GraphPlacedLink> links) noexcept {
    if (links.IsEmpty()) {
        return;
    }

    algo::Sort(links, [](const GraphPlacedLink& left, const GraphPlacedLink& right) noexcept {
        return left.order != right.order ? left.order < right.order
                                         : GuidLess(left.node, right.node);
    });
    const Vec2 center = (path.start + path.end) * 0.5f + path.Normal() * GraphArrowLinkOffset;
    const float first = -0.5f * static_cast<float>(links.Size() - 1);
    for (usize index = 0; index < links.Size(); ++index) {
        GraphPlacedLink& link = links[index];
        const float along = (first + static_cast<float>(index)) * link.size.x;
        link.position = center + path.direction * along - link.size * 0.5f;
    }
}

} // namespace rocks::editor
