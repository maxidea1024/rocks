#include "../Private/GraphGestureRules.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 캔버스 몸짓 규칙 시험이다(Docs/Design/NodeGraph 11.4절 NG5c — UE FGraphSelectionManager
// ClickedOnNode·StartDraggingNode, FMarqueeOperation, ApplyMarqueeSelection, ComputeEdgePanAmount,
// 격자 맞춤과 같은 결과).

using namespace rocks;

namespace graph_gesture_rules_tests_file {

using editor::ApplyMarquee;
using editor::ApplyNodeClick;
using editor::ApplyNodeDragStart;
using editor::ComputeGraphEdgePan;
using editor::GraphMarqueeMode;
using editor::GraphPointerModifiers;
using editor::MarqueeModeFor;
using editor::SameSelection;
using editor::SnapToGraphGrid;

namespace {

constexpr float Tolerance = 1e-3f;
constexpr Guid NodeA{1, 1};
constexpr Guid NodeB{1, 2};
constexpr Guid NodeC{1, 3};
constexpr Guid NodeD{1, 4};

constexpr GraphPointerModifiers None{};
constexpr GraphPointerModifiers Shift{.shift = true};
constexpr GraphPointerModifiers Control{.control = true};
constexpr GraphPointerModifiers Alt{.alt = true};

bool Near(float a, float b) noexcept {
    return math::Abs(a - b) <= Tolerance;
}

// ids로 집합을 만든다(넣은 순서대로).
OrderedSet<Guid> SetOf(Allocator& allocator, std::initializer_list<Guid> ids) noexcept {
    OrderedSet<Guid> set(allocator);
    for (const Guid& id : ids) {
        (void)set.Add(Guid(id));
    }

    return set;
}

// set이 ids를 그 순서대로 담는지다.
bool Holds(const OrderedSet<Guid>& set, std::initializer_list<Guid> ids) noexcept {
    if (set.Count() != ids.size()) {
        return false;
    }

    const Guid* expected = ids.begin();
    bool same = true;
    set.ForEach([&](const Guid& id) noexcept {
        same = same && id == *expected;
        ++expected;
    });
    return same;
}

// UE 식 그대로의 자동 pan 한 축 값이다.
float UeEdgePan(float distanceInside) noexcept {
    return 2.0f * platform::PlatformMath::Pow(distanceInside, 0.6f);
}

} // namespace

// marquee 종류: Ctrl이 Shift보다, Shift가 Alt보다 먼저다.
TEST(GraphView_GestureMarqueeMode) {
    CHECK(MarqueeModeFor(None) == GraphMarqueeMode::Replace);
    CHECK(MarqueeModeFor(Shift) == GraphMarqueeMode::Add);
    CHECK(MarqueeModeFor(Alt) == GraphMarqueeMode::Remove);
    CHECK(MarqueeModeFor(Control) == GraphMarqueeMode::Invert);
    CHECK(MarqueeModeFor({.control = true, .shift = true, .alt = true}) ==
          GraphMarqueeMode::Invert);
    CHECK(MarqueeModeFor({.shift = true, .alt = true}) == GraphMarqueeMode::Add);
}

// 클릭: Shift는 더하기(이미 있으면 그대로), Ctrl은 뒤집기, 없으면 그 노드만.
TEST(GraphView_GestureNodeClick) {
    SystemAllocator allocator;
    OrderedSet<Guid> selection = SetOf(allocator, {NodeA, NodeB});
    REQUIRE(ApplyNodeClick(selection, NodeC, Shift));
    CHECK(Holds(selection, {NodeA, NodeB, NodeC}));
    REQUIRE(ApplyNodeClick(selection, NodeA, Shift));
    CHECK(Holds(selection, {NodeA, NodeB, NodeC}));
    REQUIRE(ApplyNodeClick(selection, NodeB, Control));
    CHECK(Holds(selection, {NodeA, NodeC}));
    REQUIRE(ApplyNodeClick(selection, NodeB, Control));
    CHECK(Holds(selection, {NodeA, NodeC, NodeB}));
    // Shift와 Ctrl이 함께면 Shift(더하기)다.
    REQUIRE(ApplyNodeClick(selection, NodeA, {.control = true, .shift = true}));
    CHECK(Holds(selection, {NodeA, NodeC, NodeB}));
    REQUIRE(ApplyNodeClick(selection, NodeC, None));
    CHECK(Holds(selection, {NodeC}));
    // Alt만은 수식키 없음과 같다.
    REQUIRE(ApplyNodeClick(selection, NodeD, Alt));
    CHECK(Holds(selection, {NodeD}));
}

// drag 시작: 선택된 노드면 그대로, 아니면 Ctrl·Shift는 더하고 없으면 그 노드만.
TEST(GraphView_GestureDragStart) {
    SystemAllocator allocator;
    OrderedSet<Guid> selection = SetOf(allocator, {NodeA, NodeB});
    REQUIRE(ApplyNodeDragStart(selection, NodeB, None));
    CHECK(Holds(selection, {NodeA, NodeB}));
    REQUIRE(ApplyNodeDragStart(selection, NodeC, Control));
    CHECK(Holds(selection, {NodeA, NodeB, NodeC}));
    REQUIRE(ApplyNodeDragStart(selection, NodeD, Shift));
    CHECK(Holds(selection, {NodeA, NodeB, NodeC, NodeD}));
    // 선택된 노드는 Ctrl이어도 빼지 않는다(클릭과 다르다).
    REQUIRE(ApplyNodeDragStart(selection, NodeA, Control));
    CHECK(Holds(selection, {NodeA, NodeB, NodeC, NodeD}));
    OrderedSet<Guid> other = SetOf(allocator, {NodeA, NodeB});
    REQUIRE(ApplyNodeDragStart(other, NodeC, None));
    CHECK(Holds(other, {NodeC}));
}

// marquee 적용: 바꾸기·더하기·빼기·반전(대칭차), 순서는 지금 선택 뒤 새 노드.
TEST(GraphView_GestureMarqueeApply) {
    SystemAllocator allocator;
    const OrderedSet<Guid> current = SetOf(allocator, {NodeA, NodeB});
    const OrderedSet<Guid> affected = SetOf(allocator, {NodeB, NodeC});
    OrderedSet<Guid> out(allocator);
    REQUIRE(ApplyMarquee(current, affected, GraphMarqueeMode::Replace, out));
    CHECK(Holds(out, {NodeB, NodeC}));
    REQUIRE(ApplyMarquee(current, affected, GraphMarqueeMode::Add, out));
    CHECK(Holds(out, {NodeA, NodeB, NodeC}));
    REQUIRE(ApplyMarquee(current, affected, GraphMarqueeMode::Remove, out));
    CHECK(Holds(out, {NodeA}));
    REQUIRE(ApplyMarquee(current, affected, GraphMarqueeMode::Invert, out));
    CHECK(Holds(out, {NodeA, NodeC}));

    // 빈 영향의 바꾸기는 비운다(빈 곳을 끈 marquee).
    const OrderedSet<Guid> nothing(allocator);
    REQUIRE(ApplyMarquee(current, nothing, GraphMarqueeMode::Replace, out));
    CHECK(out.IsEmpty());
    REQUIRE(ApplyMarquee(current, nothing, GraphMarqueeMode::Invert, out));
    CHECK(Holds(out, {NodeA, NodeB}));
}

// 같은 선택은 순서와 무관하다.
TEST(GraphView_GestureSameSelection) {
    SystemAllocator allocator;
    CHECK(SameSelection(SetOf(allocator, {NodeA, NodeB}), SetOf(allocator, {NodeB, NodeA})));
    CHECK(!SameSelection(SetOf(allocator, {NodeA, NodeB}), SetOf(allocator, {NodeA})));
    CHECK(!SameSelection(SetOf(allocator, {NodeA, NodeB}), SetOf(allocator, {NodeA, NodeC})));
    CHECK(SameSelection(SetOf(allocator, {}), SetOf(allocator, {})));
}

// 자동 pan: 가운데는 0, 가장자리 30 안은 2 × (30 − 거리)^0.6, 밖으로 멀면 최대 200, 앞 가장자리
// 먼저.
TEST(GraphView_GestureEdgePan) {
    const Vec2 size{800.0f, 600.0f};
    const Vec2 middle = ComputeGraphEdgePan({400.0f, 300.0f}, size);
    CHECK(middle.x == 0.0f && middle.y == 0.0f);
    // 경계 바로 안쪽(31)은 0이다.
    CHECK(ComputeGraphEdgePan({31.0f, 300.0f}, size).x == 0.0f);
    // 경계(30)는 0^0.6 = 0이다.
    CHECK(Near(ComputeGraphEdgePan({30.0f, 300.0f}, size).x, 0.0f));
    CHECK(Near(ComputeGraphEdgePan({10.0f, 300.0f}, size).x, -UeEdgePan(20.0f)));
    CHECK(Near(ComputeGraphEdgePan({790.0f, 300.0f}, size).x, UeEdgePan(20.0f)));
    CHECK(Near(ComputeGraphEdgePan({400.0f, 5.0f}, size).y, -UeEdgePan(25.0f)));
    CHECK(Near(ComputeGraphEdgePan({400.0f, 600.0f}, size).y, UeEdgePan(30.0f)));
    // 패널 밖으로 멀리 나가도 최대 200이다.
    CHECK(Near(ComputeGraphEdgePan({-100000.0f, 300.0f}, size).x, -200.0f));
    CHECK(Near(ComputeGraphEdgePan({400.0f, 100000.0f}, size).y, 200.0f));
    // 패널이 60보다 좁으면 앞 가장자리 규칙이 먼저다(UE 그대로).
    CHECK(ComputeGraphEdgePan({25.0f, 300.0f}, {50.0f, 600.0f}).x < 0.0f);
}

// 격자 맞춤: 16에 반올림, 0.5 경계는 위로(UE RoundToFloat = Floor(x + 0.5)).
TEST(GraphView_GestureSnap) {
    const Vec2 snapped = SnapToGraphGrid({7.9f, 8.0f});
    CHECK(Near(snapped.x, 0.0f) && Near(snapped.y, 16.0f));
    const Vec2 negative = SnapToGraphGrid({-8.0f, -8.1f});
    CHECK(Near(negative.x, 0.0f) && Near(negative.y, -16.0f));
    const Vec2 far = SnapToGraphGrid({1000.0f, -1000.0f});
    CHECK(Near(far.x, 1008.0f) && Near(far.y, -992.0f));
}

} // namespace graph_gesture_rules_tests_file
