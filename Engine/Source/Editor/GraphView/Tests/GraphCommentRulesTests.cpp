#include "../Private/GraphCommentRules.h"
#include "../Private/GraphGestureRules.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 주석 상자 규칙 시험이다(Docs/Design/NodeGraph 11.4.12절 NG6b1 — UE SGraphNodeResizable
// FindMouseZone, SGraphNodeComment IsNodeUnderComment와 같은 결과): 자리 판정(제목이 낮을 때·축소할
// 때), 안에 든 것 모으기, 그리는 순서, 새 상자, 글자색.

using namespace rocks;

namespace graph_comment_rules_tests_file {

using editor::CollectGraphCommentContents;
using editor::FindGraphCommentZone;
using editor::GraphBoxItem;
using editor::GraphCommentHolds;
using editor::GraphCommentTextColor;
using editor::GraphCommentZone;
using editor::MakeGraphCommentBox;
using editor::SortGraphCommentsForPaint;

namespace {

constexpr Vec2 ZoneSize{400, 200};
constexpr float ZoneTitle = 36;
constexpr Guid BoxA{2, 1};
constexpr Guid BoxB{2, 2};
constexpr Guid BoxC{2, 3};
constexpr Guid BoxNodeA{3, 1};
constexpr Guid BoxNodeB{3, 2};
constexpr Guid BoxNodeC{3, 3};

struct ZoneCase {
    Vec2 local;
    GraphCommentZone zone;
};

GraphCommentZone ZoneAt(Vec2 local, float zoom = 1, float title = ZoneTitle) noexcept {
    return FindGraphCommentZone(ZoneSize, title, zoom, local);
}

GraphBoxItem BoxItem(Guid id, Vec2 min, Vec2 max, bool moveContents = true) noexcept {
    return {.id = id, .box = Box2<float>(min, max), .moveContents = moveContents};
}

// set이 ids와 같은 집합인지다.
bool BoxSetIs(const OrderedSet<Guid>& set, std::initializer_list<Guid> ids) noexcept {
    if (set.Count() != ids.size()) {
        return false;
    }

    for (const Guid& id : ids) {
        if (!set.Contains(id)) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(GraphView_CommentRulesZone) {
    const ZoneCase cases[] = {
        {{200, 20}, GraphCommentZone::Title},        {{200, 36}, GraphCommentZone::Title},
        {{200, 37}, GraphCommentZone::None},         {{200, 100}, GraphCommentZone::None},
        {{200, 5}, GraphCommentZone::Top},           {{200, 10}, GraphCommentZone::Top},
        {{200, 195}, GraphCommentZone::Bottom},      {{200, 190}, GraphCommentZone::None},
        {{5, 100}, GraphCommentZone::Left},          {{395, 100}, GraphCommentZone::Right},
        {{390, 100}, GraphCommentZone::None},        {{5, 5}, GraphCommentZone::TopLeft},
        {{395, 5}, GraphCommentZone::TopRight},      {{5, 195}, GraphCommentZone::BottomLeft},
        {{395, 195}, GraphCommentZone::BottomRight}, {{5, 20}, GraphCommentZone::Left},
        {{-1, 20}, GraphCommentZone::None},          {{200, -1}, GraphCommentZone::None},
        {{400, 20}, GraphCommentZone::None},         {{200, 200}, GraphCommentZone::None},
    };
    for (const ZoneCase& test : cases) {
        CHECK(ZoneAt(test.local) == test.zone);
    }
}

// 축소하면 가장자리가 그래프 단위로 두꺼워지고(화면 두께는 그대로), 확대해도 얇아지지 않는다.
TEST(GraphView_CommentRulesZoneZoom) {
    CHECK(ZoneAt({15, 100}) == GraphCommentZone::None);
    CHECK(ZoneAt({15, 100}, 0.5f) == GraphCommentZone::Left);
    CHECK(ZoneAt({15, 100}, 2.0f) == GraphCommentZone::None);
    CHECK(ZoneAt({9, 100}, 2.0f) == GraphCommentZone::Left);

    // 낮은 제목(가장자리의 1.5배 이하)은 위쪽 40%만 가장자리다.
    CHECK(ZoneAt({200, 4}, 1, 12) == GraphCommentZone::Top);
    CHECK(ZoneAt({200, 6}, 1, 12) == GraphCommentZone::Title);
    CHECK(ZoneAt({200, 13}, 1, 12) == GraphCommentZone::None);
    // 제목이 가장자리보다도 낮으면 가장자리 두께만큼을 제목으로 본다.
    CHECK(ZoneAt({200, 3}, 1, 4) == GraphCommentZone::Top);
    CHECK(ZoneAt({200, 8}, 1, 4) == GraphCommentZone::Title);
    // 많이 축소하면 여느 제목도 낮은 제목이다(가장자리 40, 제목 36).
    CHECK(ZoneAt({200, 10}, 0.25f) == GraphCommentZone::Top);
    CHECK(ZoneAt({200, 20}, 0.25f) == GraphCommentZone::Title);
}

TEST(GraphView_CommentRulesHolds) {
    const Box2<float> box({0, 0}, {100, 100});
    CHECK(GraphCommentHolds(box, Box2<float>({10, 10}, {90, 90})));
    CHECK(GraphCommentHolds(box, box));
    CHECK(!GraphCommentHolds(box, Box2<float>({10, 10}, {100.5f, 90})));
    CHECK(!GraphCommentHolds(box, Box2<float>({-0.5f, 10}, {90, 90})));
    CHECK(!GraphCommentHolds(box, Box2<float>({200, 200}, {210, 210})));
}

TEST(GraphView_CommentRulesContents) {
    SystemAllocator allocator;
    // A가 B를 담고 B가 노드 A를 담는다. 노드 B는 A 안, 노드 C는 A 가장자리에 걸친다.
    const GraphBoxItem nodes[] = {BoxItem(BoxNodeA, {30, 30}, {60, 60}),
                                  BoxItem(BoxNodeB, {120, 120}, {180, 180}),
                                  BoxItem(BoxNodeC, {190, 20}, {230, 40})};
    GraphBoxItem comments[] = {BoxItem(BoxA, {0, 0}, {200, 200}),
                               BoxItem(BoxB, {20, 20}, {100, 100}),
                               BoxItem(BoxC, {300, 0}, {400, 100})};
    const auto collect = [&](std::initializer_list<Guid> from, OrderedSet<Guid>& outNodes,
                             OrderedSet<Guid>& outComments) noexcept {
        OrderedSet<Guid> roots(allocator);
        for (const Guid& id : from) {
            (void)roots.Add(Guid(id));
        }

        return static_cast<bool>(
            CollectGraphCommentContents(nodes, comments, roots, outNodes, outComments));
    };

    {
        OrderedSet<Guid> movedNodes(allocator);
        OrderedSet<Guid> movedComments(allocator);
        REQUIRE(collect({BoxA}, movedNodes, movedComments));
        CHECK(BoxSetIs(movedNodes, {BoxNodeA, BoxNodeB}));
        CHECK(BoxSetIs(movedComments, {BoxA, BoxB}));
    }

    {
        // 이미 담긴 것은 한 번만이고, 안의 것까지 뿌리여도 같다.
        OrderedSet<Guid> movedNodes(allocator);
        REQUIRE(movedNodes.Add(Guid(BoxNodeC)));
        REQUIRE(movedNodes.Add(Guid(BoxNodeA)));
        OrderedSet<Guid> movedComments(allocator);
        REQUIRE(collect({BoxA, BoxB}, movedNodes, movedComments));
        CHECK(BoxSetIs(movedNodes, {BoxNodeA, BoxNodeB, BoxNodeC}));
        CHECK(BoxSetIs(movedComments, {BoxA, BoxB}));
    }

    {
        // 묶음 이동을 끈 안쪽 상자는 자신만 따라가고, 노드 A는 바깥 상자가 담아 여전히 움직인다.
        comments[1].moveContents = false;
        OrderedSet<Guid> movedNodes(allocator);
        OrderedSet<Guid> movedComments(allocator);
        REQUIRE(collect({BoxB}, movedNodes, movedComments));
        CHECK(movedNodes.IsEmpty() && BoxSetIs(movedComments, {BoxB}));
        comments[0].moveContents = false;
        REQUIRE(collect({BoxA}, movedNodes, movedComments));
        CHECK(movedNodes.IsEmpty() && BoxSetIs(movedComments, {BoxA, BoxB}));
    }

    {
        // 같은 크기로 겹쳐 서로를 담아도 끝나고 한 번씩만 담는다.
        comments[0] = BoxItem(BoxA, {0, 0}, {100, 100});
        comments[1] = BoxItem(BoxB, {0, 0}, {100, 100});
        OrderedSet<Guid> movedNodes(allocator);
        OrderedSet<Guid> movedComments(allocator);
        REQUIRE(collect({BoxB}, movedNodes, movedComments));
        CHECK(BoxSetIs(movedNodes, {BoxNodeA}));
        CHECK(BoxSetIs(movedComments, {BoxA, BoxB}));
    }
}

// 넓은 것이 먼저(아래)고, 넓이가 같으면 문서 순서다.
TEST(GraphView_CommentRulesPaintOrder) {
    SystemAllocator allocator;
    const GraphBoxItem comments[] = {
        BoxItem(BoxA, {0, 0}, {10, 10}), BoxItem(BoxB, {0, 0}, {100, 100}),
        BoxItem(BoxC, {50, 50}, {60, 60}), BoxItem(BoxNodeA, {0, 0}, {-5, 40})};
    Array<usize> order(allocator);
    REQUIRE(SortGraphCommentsForPaint(comments, order));
    REQUIRE(order.Size() == 4);
    CHECK(order[0] == 1 && order[1] == 0 && order[2] == 2 && order[3] == 3);
    REQUIRE(SortGraphCommentsForPaint({}, order));
    CHECK(order.IsEmpty());
}

TEST(GraphView_CommentRulesNewBox) {
    // 선택이 없으면 격자에 맞춘 점에 기본 크기다.
    const Box2<float> alone = MakeGraphCommentBox({}, {101, 37});
    CHECK(alone.min == Vec2(96, 32) && alone.Size() == editor::GraphCommentDefaultSize);

    // 선택을 50 넓혀 감싸고 네 변을 바깥쪽 격자에 맞춘다.
    const Box2<float> boxes[] = {Box2<float>({100, 100}, {200, 150}),
                                 Box2<float>({-20, 120}, {40, 180})};
    const Box2<float> around = MakeGraphCommentBox(boxes, {900, 900});
    CHECK(around.min == Vec2(-80, 48));
    CHECK(around.max == Vec2(256, 240));
}

TEST(GraphView_CommentRulesTextColor) {
    const LinearColor onLight = GraphCommentTextColor(LinearColor(0.9f, 0.9f, 0.9f, 1));
    const LinearColor onDark = GraphCommentTextColor(LinearColor(0.09f, 0.09f, 0.09f, 1));
    CHECK(onLight.Luminance() < 0.1f);
    CHECK(onDark.Luminance() > 0.7f);
}

// 끄는 축의 크기만 격자에 맞고 반대쪽 변은 제자리다. 최소보다 줄지 않는다.
TEST(GraphView_CommentRulesResize) {
    const Box2<float> start({8, 8}, {208, 108});
    const auto resized = [&start](GraphCommentZone zone, Vec2 delta) noexcept {
        return editor::ResizeGraphCommentBox(start, zone, delta);
    };
    struct ResizeCase {
        GraphCommentZone zone;
        Vec2 delta;
        Vec2 min;
        Vec2 max;
    };
    const ResizeCase cases[] = {
        {GraphCommentZone::Right, {30, 90}, {8, 8}, {232, 108}},
        {GraphCommentZone::Left, {-30, 90}, {-16, 8}, {208, 108}},
        {GraphCommentZone::Bottom, {90, 30}, {8, 8}, {208, 136}},
        {GraphCommentZone::Top, {90, -30}, {8, -20}, {208, 108}},
        {GraphCommentZone::TopLeft, {-30, -30}, {-16, -20}, {208, 108}},
        {GraphCommentZone::TopRight, {30, -30}, {8, -20}, {232, 108}},
        {GraphCommentZone::BottomLeft, {-30, 30}, {-16, 8}, {208, 136}},
        {GraphCommentZone::BottomRight, {30, 30}, {8, 8}, {232, 136}},
        {GraphCommentZone::BottomRight, {-900, -900}, {8, 8}, {40, 40}},
        {GraphCommentZone::TopLeft, {900, 900}, {176, 76}, {208, 108}},
        {GraphCommentZone::Title, {30, 30}, {8, 8}, {208, 108}},
    };
    for (const ResizeCase& entry : cases) {
        const Box2<float> box = resized(entry.zone, entry.delta);
        CHECK(box.min == entry.min && box.max == entry.max);
    }
}

} // namespace graph_comment_rules_tests_file
