#include "../Private/GraphLinkPlacement.h"

#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

// 화살표와 연결 노드의 자리 시험이다(Docs/Design/NodeGraph 11.4.23절 GD-V169, GD-V170).
using namespace rocks;

namespace graph_link_placement_tests {

using namespace rocks::editor;

constexpr float Tolerance = 1.0e-3f;
constexpr Vec2 StateSize{100.0f, 40.0f};
constexpr Vec2 IconSize{25.0f, 25.0f};

constexpr Box2<float> StateAt(float x, float y) noexcept {
    return Box2<float>(Vec2{x, y}, Vec2{x, y} + StateSize);
}

bool Near(Vec2 value, float x, float y) noexcept {
    return value.Equals(Vec2{x, y}, Tolerance);
}

GraphPlacedLink Link(uint64 id, int64 order) noexcept {
    return GraphPlacedLink{.node = Guid{1, id}, .order = order, .size = IconSize, .position = {}};
}

Vec2 CenterOf(const GraphPlacedLink& link) noexcept {
    return link.position + link.size * 0.5f;
}

TEST(GraphLinkPlacement_PathBetweenBoxes) {
    // 가로로 떨어진 두 상자는 마주 보는 변의 가운데를 잇는다.
    const GraphArrowPath right = ComputeGraphArrowPath(StateAt(0, 0), StateAt(300, 0));
    CHECK(Near(right.start, 100, 20) && Near(right.end, 300, 20));
    CHECK(Near(right.direction, 1, 0) && Near(right.Normal(), 0, -1));
    const GraphArrowPath left = ComputeGraphArrowPath(StateAt(300, 0), StateAt(0, 0));
    CHECK(Near(left.start, 300, 20) && Near(left.end, 100, 20));
    CHECK(Near(left.direction, -1, 0) && Near(left.Normal(), 0, 1));

    const GraphArrowPath down = ComputeGraphArrowPath(StateAt(0, 0), StateAt(0, 200));
    CHECK(Near(down.start, 50, 40) && Near(down.end, 50, 200) && Near(down.direction, 0, 1));
    // 비스듬하면 모서리에서 만난다.
    const GraphArrowPath diagonal = ComputeGraphArrowPath(StateAt(0, 0), StateAt(300, 300));
    CHECK(Near(diagonal.start, 100, 40) && Near(diagonal.end, 300, 300));

    // 크기가 없는 상자는 점이다.
    const Vec2 pointer{250.0f, 20.0f};
    const GraphArrowPath drag = ComputeGraphArrowPath(StateAt(0, 0), Box2<float>(pointer, pointer));
    CHECK(Near(drag.start, 100, 20) && Near(drag.end, 250, 20));
}

TEST(GraphLinkPlacement_SameAndOverlappingBoxes) {
    // 자기 자신이면 위쪽 변의 가운데이고 오른쪽을 본다.
    const GraphArrowPath self = ComputeGraphArrowPath(StateAt(0, 0), StateAt(0, 0));
    CHECK(Near(self.start, 50, 0) && Near(self.end, 50, 0) && Near(self.direction, 1, 0));
    const GraphArrowShape shape = ComputeGraphArrowShape(self);
    CHECK(!shape.hasLine && shape.start.IsFinite() && shape.tip.IsFinite());
    GraphPlacedLink only[] = {Link(1, 0)};
    PlaceGraphLinks(self, only);
    CHECK(Near(CenterOf(only[0]), 50, -GraphArrowLinkOffset));

    // 겹친 두 상자의 가운데는 둘의 안쪽이다. 그래도 점은 변에 있다.
    const Box2<float> first = StateAt(0, 0);
    const Box2<float> second = StateAt(40, 10);
    const GraphArrowPath path = ComputeGraphArrowPath(first, second);
    CHECK(!first.ContainsStrictly(path.start) && !second.ContainsStrictly(path.end));
    CHECK(path.direction.IsNormalized(Tolerance));
}

TEST(GraphLinkPlacement_ArrowShape) {
    const GraphArrowShape shape =
        ComputeGraphArrowShape(ComputeGraphArrowPath(StateAt(0, 0), StateAt(300, 0)));
    CHECK(Near(shape.start, 108, 14) && Near(shape.tip, 292, 14));
    CHECK(Near(shape.lineEnd, 292 - 6.4f, 14) && shape.hasLine);
    // 반대로 가는 화살표는 다른 쪽으로 비킨다.
    const GraphArrowShape back =
        ComputeGraphArrowShape(ComputeGraphArrowPath(StateAt(300, 0), StateAt(0, 0)));
    CHECK(Near(back.start, 292, 26) && Near(back.tip, 108, 26));
    // 화살촉 둘도 들어가지 않는 사이에는 선이 없다.
    CHECK(!ComputeGraphArrowShape(ComputeGraphArrowPath(StateAt(0, 0), StateAt(110, 0))).hasLine);
}

TEST(GraphLinkPlacement_LinksInOrder) {
    const GraphArrowPath path = ComputeGraphArrowPath(StateAt(0, 0), StateAt(300, 0));
    // 하나면 가운데에서 위로 떨어진 자리다.
    GraphPlacedLink one[] = {Link(1, 5)};
    PlaceGraphLinks(path, one);
    CHECK(Near(CenterOf(one[0]), 200, 20 - GraphArrowLinkOffset));

    // 차례가 작은 것이 출발에 가깝고, 같으면 id 순이다.
    GraphPlacedLink three[] = {Link(3, 1), Link(9, 0), Link(2, 1)};
    PlaceGraphLinks(path, three);
    CHECK(three[0].node == (Guid{1, 9}) && three[1].node == (Guid{1, 2}) &&
          three[2].node == (Guid{1, 3}));
    CHECK(Near(CenterOf(three[0]), 175, -4) && Near(CenterOf(three[1]), 200, -4) &&
          Near(CenterOf(three[2]), 225, -4));

    // 반대로 가는 것은 아래에 놓이고, 첫째가 그 출발에 가깝다.
    GraphPlacedLink back[] = {Link(1, 0), Link(2, 1)};
    PlaceGraphLinks(ComputeGraphArrowPath(StateAt(300, 0), StateAt(0, 0)), back);
    CHECK(Near(CenterOf(back[0]), 212.5f, 44) && Near(CenterOf(back[1]), 187.5f, 44));
    PlaceGraphLinks(path, {});
}

} // namespace graph_link_placement_tests
