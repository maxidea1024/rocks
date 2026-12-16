#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <NodeGraphTools/GraphAutoLayout.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// 자동 배치 계산 시험이다(Docs/Design/NodeGraph 11.4.9절 NG6a GD-V85): 사슬 층과 곧은 연결, 결과
// 노드로 모이는 나무의 핀 순서·겹침 풀기, 같은 자리를 바라는 두 노드, 긴 연결·가지·순환·한 노드 안
// 연결, 곁가지 끝 당기기, 연결 요소 쌓기, 격자·간격·겹침 없음, 두 번 걸기, 입력 순서 무관, 빈
// 입력·노드 하나, 오류.

using namespace rocks;

namespace rocks::nodegraph_tools_test::graph_auto_layout_tests_file {

using namespace rocks::nodegraph;

constexpr Guid LayoutA{0, 1};
constexpr Guid LayoutB{0, 2};
constexpr Guid LayoutC{0, 3};
constexpr Guid LayoutD{0, 4};
constexpr Guid LayoutE{0, 5};
constexpr Guid LayoutRoot{0, 10};
// 둘 사이에 남아야 하는 가장 작은 빈틈이다(기본 간격 가운데 가장 작은 nodeSpacing).
constexpr float LayoutMinimumGap = AutoLayoutNodeSpacing;

ArrangeNode LayoutNode(Guid id, float x, float y, float w, float h) noexcept {
    return ArrangeNode{id, Vec2{x, y}, Vec2{w, h}};
}

Vec2 PlacedAt(const Array<ArrangedPosition>& placed, Guid id) noexcept {
    for (const ArrangedPosition& entry : placed) {
        if (entry.node == id) {
            return entry.position;
        }
    }

    return Vec2{-1.0e9f, -1.0e9f};
}

bool OnGrid(float value) noexcept {
    const float cells = value / AutoLayoutSnap;
    return cells == static_cast<float>(static_cast<int64>(cells));
}

// 모든 위치가 격자 위이고 두 노드 사이에 한 축으로 빈틈이 남는다.
bool GridAndSeparated(Span<const ArrangeNode> nodes,
                      const Array<ArrangedPosition>& placed) noexcept {
    if (placed.Size() != nodes.Size()) {
        return false;
    }

    for (usize i = 0; i < nodes.Size(); ++i) {
        const Vec2 a = PlacedAt(placed, nodes[i].node);
        if (!OnGrid(a.x) || !OnGrid(a.y)) {
            return false;
        }

        for (usize j = i + 1; j < nodes.Size(); ++j) {
            const Vec2 b = PlacedAt(placed, nodes[j].node);
            const Vec2 sa = nodes[i].size;
            const Vec2 sb = nodes[j].size;
            const bool apart =
                a.x + sa.x + LayoutMinimumGap <= b.x || b.x + sb.x + LayoutMinimumGap <= a.x ||
                a.y + sa.y + LayoutMinimumGap <= b.y || b.y + sb.y + LayoutMinimumGap <= a.y;
            if (!apart) {
                return false;
            }
        }
    }

    return true;
}

// 결과를 입력 위치로 되먹인 노드 목록이다.
bool Relaid(Span<const ArrangeNode> nodes, const Array<ArrangedPosition>& placed,
            Array<ArrangeNode>& out) noexcept {
    out.Clear();
    for (const ArrangeNode& node : nodes) {
        if (!out.TryPushBack(ArrangeNode{node.node, PlacedAt(placed, node.node), node.size})) {
            return false;
        }
    }

    return true;
}

bool SamePlacement(Span<const ArrangeNode> nodes, const Array<ArrangedPosition>& left,
                   const Array<ArrangedPosition>& right) noexcept {
    for (const ArrangeNode& node : nodes) {
        const Vec2 a = PlacedAt(left, node.node);
        const Vec2 b = PlacedAt(right, node.node);
        if (a.x != b.x || a.y != b.y) {
            return false;
        }
    }

    return true;
}

// 머티리얼 모양 나무: 결과 노드 Root의 입력 핀 셋(32·64·96)에 P1→96, P2→32, P3→64.
struct TreeSample {
    ArrangeNode nodes[4] = {
        LayoutNode(LayoutRoot, 1000, 0, 128, 128), LayoutNode(LayoutA, 0, 0, 128, 32),
        LayoutNode(LayoutB, 0, 100, 128, 32), LayoutNode(LayoutC, 0, 200, 128, 32)};
    ArrangeLink links[3] = {{LayoutA, 16.0f, LayoutRoot, 96.0f},
                            {LayoutB, 16.0f, LayoutRoot, 32.0f},
                            {LayoutC, 16.0f, LayoutRoot, 64.0f}};
};

} // namespace rocks::nodegraph_tools_test::graph_auto_layout_tests_file

using namespace rocks::nodegraph_tools_test::graph_auto_layout_tests_file;
using namespace rocks::nodegraph;

TEST(GraphAutoLayout_ChainLayersStraight) {
    SystemAllocator allocator;
    const ArrangeNode nodes[] = {LayoutNode(LayoutA, 500, 300, 100, 64),
                                 LayoutNode(LayoutB, 0, 0, 100, 64),
                                 LayoutNode(LayoutC, 200, 900, 100, 64)};
    const ArrangeLink links[] = {{LayoutA, 32.0f, LayoutB, 32.0f},
                                 {LayoutB, 32.0f, LayoutC, 32.0f}};
    Array<ArrangedPosition> placed(allocator);
    REQUIRE(ComputeAutoLayout(nodes, links, {}, allocator, placed));
    REQUIRE(placed.Size() == 3);
    // 입력 순서로 담고, 폭 100은 격자 112로 올려 열 간격 96을 둔다. 연결은 곧다.
    CHECK(placed[0].node == LayoutA && placed[1].node == LayoutB && placed[2].node == LayoutC);
    CHECK(PlacedAt(placed, LayoutA).x == 0.0f && PlacedAt(placed, LayoutA).y == 0.0f);
    CHECK(PlacedAt(placed, LayoutB).x == 208.0f && PlacedAt(placed, LayoutB).y == 0.0f);
    CHECK(PlacedAt(placed, LayoutC).x == 416.0f && PlacedAt(placed, LayoutC).y == 0.0f);
}

TEST(GraphAutoLayout_TreeFollowsPinOrder) {
    SystemAllocator allocator;
    const TreeSample tree;
    Array<ArrangedPosition> placed(allocator);
    REQUIRE(ComputeAutoLayout(tree.nodes, tree.links, {}, allocator, placed));
    // 핀 순서 P2(32)·P3(64)·P1(96)로 줄 서고, 겹침을 풀어 평균이 바라는 자리에 온다.
    CHECK(PlacedAt(placed, LayoutRoot).x == 224.0f && PlacedAt(placed, LayoutRoot).y == 16.0f);
    CHECK(PlacedAt(placed, LayoutB).x == 0.0f && PlacedAt(placed, LayoutB).y == 0.0f);
    CHECK(PlacedAt(placed, LayoutC).x == 0.0f && PlacedAt(placed, LayoutC).y == 64.0f);
    CHECK(PlacedAt(placed, LayoutA).x == 0.0f && PlacedAt(placed, LayoutA).y == 128.0f);
    CHECK(GridAndSeparated(tree.nodes, placed));
}

TEST(GraphAutoLayout_SameDesiredSpreads) {
    SystemAllocator allocator;
    const ArrangeNode nodes[] = {LayoutNode(LayoutRoot, 500, 0, 128, 128),
                                 LayoutNode(LayoutA, 0, 0, 128, 32),
                                 LayoutNode(LayoutB, 0, 10, 128, 32)};
    const ArrangeLink links[] = {{LayoutA, 16.0f, LayoutRoot, 64.0f},
                                 {LayoutB, 16.0f, LayoutRoot, 64.0f}};
    Array<ArrangedPosition> placed(allocator);
    REQUIRE(ComputeAutoLayout(nodes, links, {}, allocator, placed));
    // 둘 다 위쪽 48을 바란다 — 원래 y 순으로 간격을 두고 48 둘레(16·80)에 놓인다.
    CHECK(PlacedAt(placed, LayoutRoot).y == 0.0f);
    CHECK(PlacedAt(placed, LayoutA).y == 16.0f);
    CHECK(PlacedAt(placed, LayoutB).y == 80.0f);
}

TEST(GraphAutoLayout_LongEdgeFanAndCycle) {
    SystemAllocator allocator;
    Array<ArrangedPosition> placed(allocator);

    // 긴 연결 A→C와 사슬 A→B→C: A가 가장 왼쪽 층이다.
    const ArrangeNode chain[] = {LayoutNode(LayoutA, 0, 0, 64, 32),
                                 LayoutNode(LayoutB, 0, 50, 64, 32),
                                 LayoutNode(LayoutC, 0, 100, 64, 32)};
    const ArrangeLink longLinks[] = {{LayoutA, 16.0f, LayoutB, 16.0f},
                                     {LayoutB, 16.0f, LayoutC, 16.0f},
                                     {LayoutA, 16.0f, LayoutC, 16.0f}};
    REQUIRE(ComputeAutoLayout(chain, longLinks, {}, allocator, placed));
    CHECK(PlacedAt(placed, LayoutA).x < PlacedAt(placed, LayoutB).x);
    CHECK(PlacedAt(placed, LayoutB).x < PlacedAt(placed, LayoutC).x);
    CHECK(GridAndSeparated(chain, placed));

    // 가지 A→B, A→C: B·C가 같은 층(원래 y 순)이다.
    const ArrangeLink fan[] = {{LayoutA, 16.0f, LayoutB, 16.0f}, {LayoutA, 16.0f, LayoutC, 16.0f}};
    REQUIRE(ComputeAutoLayout(chain, fan, {}, allocator, placed));
    CHECK(PlacedAt(placed, LayoutB).x == PlacedAt(placed, LayoutC).x);
    CHECK(PlacedAt(placed, LayoutB).y < PlacedAt(placed, LayoutC).y);
    CHECK(PlacedAt(placed, LayoutA).x < PlacedAt(placed, LayoutB).x);
    CHECK(GridAndSeparated(chain, placed));

    // 순환 A→B→A와 B→C, 한 노드 안 연결 C→C: 끝나고 겹치지 않는다.
    const ArrangeLink loop[] = {{LayoutA, 16.0f, LayoutB, 16.0f},
                                {LayoutB, 16.0f, LayoutA, 16.0f},
                                {LayoutB, 16.0f, LayoutC, 16.0f},
                                {LayoutC, 16.0f, LayoutC, 16.0f}};
    REQUIRE(ComputeAutoLayout(chain, loop, {}, allocator, placed));
    CHECK(GridAndSeparated(chain, placed));
    CHECK(PlacedAt(placed, LayoutB).x < PlacedAt(placed, LayoutC).x);
}

TEST(GraphAutoLayout_ComponentsStack) {
    SystemAllocator allocator;
    const ArrangeNode nodes[] = {
        LayoutNode(LayoutA, 20, 500, 64, 32), LayoutNode(LayoutB, 400, 520, 64, 32),
        LayoutNode(LayoutC, 0, 0, 64, 32), LayoutNode(LayoutD, 300, 10, 64, 32),
        LayoutNode(LayoutE, 50, 200, 64, 32)};
    const ArrangeLink links[] = {{LayoutA, 16.0f, LayoutB, 16.0f},
                                 {LayoutC, 16.0f, LayoutD, 16.0f}};
    Array<ArrangedPosition> placed(allocator);
    REQUIRE(ComputeAutoLayout(nodes, links, {}, allocator, placed));
    // 위쪽 순 C·D 요소, 혼자인 E, A·B 요소. 왼쪽을 맞추고 요소 사이 64.
    CHECK(PlacedAt(placed, LayoutC).x == 0.0f && PlacedAt(placed, LayoutC).y == 0.0f);
    CHECK(PlacedAt(placed, LayoutD).x == 160.0f && PlacedAt(placed, LayoutD).y == 0.0f);
    CHECK(PlacedAt(placed, LayoutE).x == 0.0f && PlacedAt(placed, LayoutE).y == 96.0f);
    CHECK(PlacedAt(placed, LayoutA).x == 0.0f && PlacedAt(placed, LayoutA).y == 192.0f);
    CHECK(PlacedAt(placed, LayoutB).x == 160.0f && PlacedAt(placed, LayoutB).y == 192.0f);
}

TEST(GraphAutoLayout_StableAndOrderFree) {
    SystemAllocator allocator;
    const TreeSample tree;
    Array<ArrangedPosition> first(allocator);
    REQUIRE(ComputeAutoLayout(tree.nodes, tree.links, {}, allocator, first));

    // 두 번 걸면 같은 결과다.
    Array<ArrangeNode> again(allocator);
    REQUIRE(Relaid(tree.nodes, first, again));
    Array<ArrangedPosition> second(allocator);
    REQUIRE(ComputeAutoLayout(again.View(), tree.links, {}, allocator, second));
    CHECK(SamePlacement(tree.nodes, first, second));

    // 입력 순서를 바꿔도 같은 결과다.
    const ArrangeNode reversedNodes[] = {tree.nodes[3], tree.nodes[2], tree.nodes[1],
                                         tree.nodes[0]};
    const ArrangeLink reversedLinks[] = {tree.links[2], tree.links[0], tree.links[1]};
    Array<ArrangedPosition> reversed(allocator);
    REQUIRE(ComputeAutoLayout(reversedNodes, reversedLinks, {}, allocator, reversed));
    CHECK(reversed[0].node == LayoutC);
    CHECK(SamePlacement(tree.nodes, first, reversed));
}

TEST(GraphAutoLayout_DanglingSinkPulled) {
    SystemAllocator allocator;
    // 사슬 A→B→C→D(D가 결과)와 쓰이지 않는 곁가지 끝 A→E.
    const ArrangeNode nodes[] = {
        LayoutNode(LayoutA, 0, 0, 64, 32), LayoutNode(LayoutB, 0, 100, 64, 32),
        LayoutNode(LayoutC, 0, 200, 64, 32), LayoutNode(LayoutD, 0, 300, 64, 32),
        LayoutNode(LayoutE, 0, 400, 64, 32)};
    const ArrangeLink links[] = {{LayoutA, 16.0f, LayoutB, 16.0f},
                                 {LayoutB, 16.0f, LayoutC, 16.0f},
                                 {LayoutC, 16.0f, LayoutD, 16.0f},
                                 {LayoutA, 16.0f, LayoutE, 16.0f}};
    Array<ArrangedPosition> placed(allocator);
    REQUIRE(ComputeAutoLayout(nodes, links, {}, allocator, placed));
    // 사슬은 곧고, E는 결과 열(D)이 아니라 A 바로 오른쪽 열(B)이다. 곧은 자리(B와 같은 높이)는
    // B가 차지해 B 아래(높이 32 + 간격 32)로 내린다. B 자리는 E 때문에 바뀌지 않는다.
    CHECK(PlacedAt(placed, LayoutA).x == 0.0f && PlacedAt(placed, LayoutA).y == 0.0f);
    CHECK(PlacedAt(placed, LayoutB).x == 160.0f && PlacedAt(placed, LayoutB).y == 0.0f);
    CHECK(PlacedAt(placed, LayoutC).x == 320.0f && PlacedAt(placed, LayoutC).y == 0.0f);
    CHECK(PlacedAt(placed, LayoutD).x == 480.0f && PlacedAt(placed, LayoutD).y == 0.0f);
    CHECK(PlacedAt(placed, LayoutE).x == 160.0f && PlacedAt(placed, LayoutE).y == 64.0f);
    CHECK(GridAndSeparated(nodes, placed));

    // 두 번 걸면 같은 결과다.
    Array<ArrangeNode> again(allocator);
    REQUIRE(Relaid(nodes, placed, again));
    Array<ArrangedPosition> second(allocator);
    REQUIRE(ComputeAutoLayout(again.View(), links, {}, allocator, second));
    CHECK(SamePlacement(nodes, placed, second));

    // 층 1 상대만 있는 끝(A→B 하나)은 당기지 않는다 — 결과 열 그대로다.
    const ArrangeLink pair[] = {{LayoutA, 16.0f, LayoutB, 16.0f}};
    REQUIRE(ComputeAutoLayout(Span<const ArrangeNode>(nodes, 2), pair, {}, allocator, placed));
    CHECK(PlacedAt(placed, LayoutB).x == 160.0f);
}

TEST(GraphAutoLayout_EmptySingleAndErrors) {
    SystemAllocator allocator;
    Array<ArrangedPosition> placed(allocator);
    REQUIRE(ComputeAutoLayout({}, {}, {}, allocator, placed));
    CHECK(placed.IsEmpty());

    // 노드 하나는 위치만 격자에 맞춘다.
    const ArrangeNode single[] = {LayoutNode(LayoutA, 5, 9, 10, 10)};
    REQUIRE(ComputeAutoLayout(single, {}, {}, allocator, placed));
    REQUIRE(placed.Size() == 1);
    CHECK(placed[0].position.x == 0.0f && placed[0].position.y == 16.0f);

    AutoLayoutOptions zeroSpacing;
    zeroSpacing.nodeSpacing = 0.0f;
    AutoLayoutOptions negativeLayer;
    negativeLayer.layerSpacing = -16.0f;
    AutoLayoutOptions zeroSnap;
    zeroSnap.snap = 0.0f;
    for (const AutoLayoutOptions* options : {&zeroSpacing, &negativeLayer, &zeroSnap}) {
        const Result<void> rejected = ComputeAutoLayout(single, {}, *options, allocator, placed);
        CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
        CHECK(placed.IsEmpty());
    }

    const ArrangeNode duplicate[] = {LayoutNode(LayoutA, 0, 0, 10, 10),
                                     LayoutNode(LayoutA, 5, 5, 10, 10)};
    const Result<void> duplicated = ComputeAutoLayout(duplicate, {}, {}, allocator, placed);
    CHECK(!duplicated && duplicated.Error() == ErrorCode::InvalidArgument);
    const ArrangeLink missing[] = {{LayoutA, 0.0f, LayoutB, 0.0f}};
    const Result<void> unknown = ComputeAutoLayout(single, missing, {}, allocator, placed);
    CHECK(!unknown && unknown.Error() == ErrorCode::InvalidArgument);
}
