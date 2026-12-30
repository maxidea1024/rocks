#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <NodeGraphTools/GraphArrange.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// 정렬·분배·쌓기·곧게 펴기 계산 시험이다(Docs/Design/NodeGraph 11.4.9절 NG6a GD-V82·GD-V83):
// 정렬 6종 목표값과 기준 노드, 분배(끝 고정·같은 간격·음수 간격·id 순), 쌓기(간격·다른 축),
// 곧게 펴기(순위·핀 쌍 평균·가지·순환·anchor·한 노드 안 연결·입력 순서 무관), 입력 오류.

using namespace rocks;

namespace rocks::nodegraph_tools_test::graph_arrange_tests_file {

using namespace rocks::nodegraph;

constexpr Guid ArrangeA{0, 1};
constexpr Guid ArrangeB{0, 2};
constexpr Guid ArrangeC{0, 3};
constexpr Guid ArrangeD{0, 4};
constexpr Guid ArrangeMissing{0, 99};
constexpr float ArrangeTolerance = 1.0e-4f;

// 비유한 값이다(상수 접기를 막아 실행 중에 0/0을 만든다).
float MakeNaN() noexcept {
    volatile float zero = 0.0f;
    return zero / zero;
}

bool Near(float left, float right) noexcept {
    return math::Abs(left - right) <= ArrangeTolerance;
}

ArrangeNode MakeNode(Guid id, float x, float y, float w, float h) noexcept {
    return ArrangeNode{id, Vec2{x, y}, Vec2{w, h}};
}

const ArrangedPosition* FindMoved(const Array<ArrangedPosition>& moved, Guid id) noexcept {
    for (const ArrangedPosition& entry : moved) {
        if (entry.node == id) {
            return &entry;
        }
    }

    return nullptr;
}

// 바뀐 노드는 결과 위치, 아니면 원래 위치다.
Vec2 FinalPosition(Span<const ArrangeNode> nodes, const Array<ArrangedPosition>& moved,
                   Guid id) noexcept {
    if (const ArrangedPosition* found = FindMoved(moved, id)) {
        return found->position;
    }

    for (const ArrangeNode& node : nodes) {
        if (node.node == id) {
            return node.position;
        }
    }

    return Vec2{};
}

} // namespace rocks::nodegraph_tools_test::graph_arrange_tests_file

using namespace rocks::nodegraph_tools_test::graph_arrange_tests_file;
using namespace rocks::nodegraph;

TEST(GraphArrange_AlignTargets) {
    SystemAllocator allocator;
    const ArrangeNode nodes[] = {MakeNode(ArrangeA, 0, 10, 100, 50),
                                 MakeNode(ArrangeB, 40, 30, 60, 20),
                                 MakeNode(ArrangeC, -20, 0, 80, 40)};
    Array<ArrangedPosition> moved(allocator);

    REQUIRE(AlignNodes(nodes, GraphAlignment::Top, {}, allocator, moved));
    REQUIRE(moved.Size() == 2);
    CHECK(moved[0].node == ArrangeA && moved[0].position.y == 0.0f && moved[0].position.x == 0.0f);
    CHECK(moved[1].node == ArrangeB && moved[1].position.y == 0.0f);

    REQUIRE(AlignNodes(nodes, GraphAlignment::Bottom, {}, allocator, moved));
    CHECK(FindMoved(moved, ArrangeA) == nullptr);
    CHECK(FinalPosition(nodes, moved, ArrangeB).y == 40.0f);
    CHECK(FinalPosition(nodes, moved, ArrangeC).y == 20.0f);

    REQUIRE(AlignNodes(nodes, GraphAlignment::Middle, {}, allocator, moved));
    const float middle = (35.0f + 40.0f + 20.0f) / 3.0f;
    CHECK(Near(FinalPosition(nodes, moved, ArrangeA).y, middle - 25.0f));
    CHECK(Near(FinalPosition(nodes, moved, ArrangeB).y, middle - 10.0f));
    CHECK(Near(FinalPosition(nodes, moved, ArrangeC).y, middle - 20.0f));

    REQUIRE(AlignNodes(nodes, GraphAlignment::Left, {}, allocator, moved));
    CHECK(FinalPosition(nodes, moved, ArrangeA).x == -20.0f);
    CHECK(FinalPosition(nodes, moved, ArrangeB).x == -20.0f);
    CHECK(FindMoved(moved, ArrangeC) == nullptr);

    REQUIRE(AlignNodes(nodes, GraphAlignment::Right, {}, allocator, moved));
    REQUIRE(moved.Size() == 1);
    CHECK(moved[0].node == ArrangeC && moved[0].position.x == 20.0f && moved[0].position.y == 0.0f);

    REQUIRE(AlignNodes(nodes, GraphAlignment::Center, {}, allocator, moved));
    const float center = (50.0f + 70.0f + 20.0f) / 3.0f;
    CHECK(Near(FinalPosition(nodes, moved, ArrangeA).x, center - 50.0f));
    CHECK(Near(FinalPosition(nodes, moved, ArrangeB).x, center - 30.0f));
    CHECK(Near(FinalPosition(nodes, moved, ArrangeC).x, center - 40.0f));
}

TEST(GraphArrange_AlignCardinalAndSingle) {
    SystemAllocator allocator;
    const ArrangeNode nodes[] = {MakeNode(ArrangeA, 0, 10, 100, 50),
                                 MakeNode(ArrangeB, 40, 30, 60, 20),
                                 MakeNode(ArrangeC, -20, 0, 80, 40)};
    Array<ArrangedPosition> moved(allocator);

    // 기준 노드(메뉴를 연 노드)의 값이 목표다.
    REQUIRE(AlignNodes(nodes, GraphAlignment::Top, Optional<Guid>(ArrangeB), allocator, moved));
    REQUIRE(moved.Size() == 2);
    CHECK(FinalPosition(nodes, moved, ArrangeA).y == 30.0f);
    CHECK(FinalPosition(nodes, moved, ArrangeC).y == 30.0f);

    const Result<void> missing =
        AlignNodes(nodes, GraphAlignment::Top, Optional<Guid>(ArrangeMissing), allocator, moved);
    CHECK(!missing && missing.Error() == ErrorCode::InvalidArgument);
    CHECK(moved.IsEmpty());

    const ArrangeNode single[] = {MakeNode(ArrangeA, 3, 7, 10, 10)};
    REQUIRE(AlignNodes(single, GraphAlignment::Right, {}, allocator, moved));
    CHECK(moved.IsEmpty());
}

TEST(GraphArrange_Distribute) {
    SystemAllocator allocator;
    Array<ArrangedPosition> moved(allocator);

    // 가운데 순 A(5)·D(35)·B(60)·C(105). 공간 90, 가운데 크기 30, 간격 20 — D는 이미 제자리.
    const ArrangeNode row[] = {MakeNode(ArrangeA, 0, 0, 10, 10), MakeNode(ArrangeB, 50, 7, 20, 10),
                               MakeNode(ArrangeC, 100, 0, 10, 10),
                               MakeNode(ArrangeD, 30, 3, 10, 10)};
    REQUIRE(DistributeNodes(row, GraphAxis::Horizontal, allocator, moved));
    REQUIRE(moved.Size() == 1);
    CHECK(moved[0].node == ArrangeB && moved[0].position.x == 60.0f && moved[0].position.y == 7.0f);

    // 음수 간격: 공간 10, 가운데 크기 50, 간격 −20.
    const ArrangeNode column[] = {MakeNode(ArrangeA, 0, 0, 10, 50),
                                  MakeNode(ArrangeB, 0, 10, 10, 50),
                                  MakeNode(ArrangeC, 0, 60, 10, 50)};
    REQUIRE(DistributeNodes(column, GraphAxis::Vertical, allocator, moved));
    REQUIRE(moved.Size() == 1);
    CHECK(moved[0].node == ArrangeB && moved[0].position.y == 30.0f);

    const ArrangeNode two[] = {MakeNode(ArrangeA, 0, 0, 10, 10), MakeNode(ArrangeB, 90, 0, 10, 10)};
    REQUIRE(DistributeNodes(two, GraphAxis::Horizontal, allocator, moved));
    CHECK(moved.IsEmpty());

    // 가운데가 같은 B·D는 id 순(B가 먼저)이다 — 입력 순서를 바꿔도 같다.
    const ArrangeNode tie[] = {MakeNode(ArrangeD, 40, 0, 10, 10), MakeNode(ArrangeA, 0, 0, 10, 10),
                               MakeNode(ArrangeB, 40, 0, 10, 10),
                               MakeNode(ArrangeC, 100, 0, 10, 10)};
    REQUIRE(DistributeNodes(tie, GraphAxis::Horizontal, allocator, moved));
    // 공간 90, 가운데 20, 간격 70/3 — B = 10 + 70/3, D = B + 10 + 70/3.
    const float gap = 70.0f / 3.0f;
    CHECK(Near(FinalPosition(tie, moved, ArrangeB).x, 10.0f + gap));
    CHECK(Near(FinalPosition(tie, moved, ArrangeD).x, 20.0f + 2.0f * gap));
}

TEST(GraphArrange_Stack) {
    SystemAllocator allocator;
    Array<ArrangedPosition> moved(allocator);
    constexpr float StackPadding = 16.0f;
    const ArrangeNode nodes[] = {MakeNode(ArrangeA, 5, 0, 30, 40),
                                 MakeNode(ArrangeB, 50, 100, 30, 20),
                                 MakeNode(ArrangeC, 0, 50, 30, 30)};
    REQUIRE(StackNodes(nodes, GraphAxis::Vertical, StackPadding, allocator, moved));
    REQUIRE(moved.Size() == 2);
    CHECK(FinalPosition(nodes, moved, ArrangeC).x == 5.0f);
    CHECK(FinalPosition(nodes, moved, ArrangeC).y == 56.0f);
    CHECK(FinalPosition(nodes, moved, ArrangeB).x == 5.0f);
    CHECK(FinalPosition(nodes, moved, ArrangeB).y == 102.0f);

    // 가로 쌓기는 위를 첫 노드에 맞춘다. 같은 x는 id 순.
    const ArrangeNode row[] = {MakeNode(ArrangeC, 0, 9, 20, 10), MakeNode(ArrangeB, 0, 4, 10, 10),
                               MakeNode(ArrangeA, -10, 2, 10, 10)};
    REQUIRE(StackNodes(row, GraphAxis::Horizontal, 2.0f * StackPadding, allocator, moved));
    CHECK(FinalPosition(row, moved, ArrangeA).x == -10.0f);
    CHECK(FinalPosition(row, moved, ArrangeB).x == 32.0f);
    CHECK(FinalPosition(row, moved, ArrangeB).y == 2.0f);
    CHECK(FinalPosition(row, moved, ArrangeC).x == 74.0f);
    CHECK(FinalPosition(row, moved, ArrangeC).y == 2.0f);

    const Result<void> negative = StackNodes(row, GraphAxis::Horizontal, -1.0f, allocator, moved);
    CHECK(!negative && negative.Error() == ErrorCode::InvalidArgument);
    const ArrangeNode single[] = {MakeNode(ArrangeA, 3, 7, 10, 10)};
    REQUIRE(StackNodes(single, GraphAxis::Vertical, StackPadding, allocator, moved));
    CHECK(moved.IsEmpty());
}

TEST(GraphArrange_StraightenPairAndOrder) {
    SystemAllocator allocator;
    Array<ArrangedPosition> moved(allocator);
    const ArrangeNode nodes[] = {MakeNode(ArrangeA, 0, 0, 50, 50),
                                 MakeNode(ArrangeB, 100, 100, 50, 50)};
    const ArrangeLink link[] = {{ArrangeA, 20.0f, ArrangeB, 10.0f}};

    // 순위가 같으면 id가 작은 A부터 — A의 출력 상대 B가 움직인다.
    REQUIRE(StraightenConnections(nodes, link, {}, allocator, moved));
    REQUIRE(moved.Size() == 1);
    CHECK(moved[0].node == ArrangeB && moved[0].position.y == 10.0f &&
          moved[0].position.x == 100.0f);

    // id를 바꾸면 작은 id A가 입력 끝이다 — A의 입력 상대 B가 움직인다.
    const ArrangeNode swapped[] = {MakeNode(ArrangeB, 0, 0, 50, 50),
                                   MakeNode(ArrangeA, 100, 100, 50, 50)};
    const ArrangeLink swappedLink[] = {{ArrangeB, 20.0f, ArrangeA, 10.0f}};
    REQUIRE(StraightenConnections(swapped, swappedLink, {}, allocator, moved));
    REQUIRE(moved.Size() == 1);
    CHECK(moved[0].node == ArrangeB && moved[0].position.y == 90.0f);

    // 같은 두 노드 사이 핀 쌍은 평균이다: ((0+10)−(100+10) + (0+30)−(100+10)) / 2 = −90.
    const ArrangeLink pairs[] = {{ArrangeA, 10.0f, ArrangeB, 10.0f},
                                 {ArrangeA, 30.0f, ArrangeB, 10.0f}};
    REQUIRE(StraightenConnections(nodes, pairs, {}, allocator, moved));
    REQUIRE(moved.Size() == 1);
    CHECK(moved[0].position.y == 10.0f);

    // 한 노드 안 연결은 무시한다.
    const ArrangeLink self[] = {{ArrangeA, 10.0f, ArrangeA, 40.0f}};
    REQUIRE(StraightenConnections(nodes, self, {}, allocator, moved));
    CHECK(moved.IsEmpty());
}

TEST(GraphArrange_StraightenChainFanCycle) {
    SystemAllocator allocator;
    Array<ArrangedPosition> moved(allocator);

    // 사슬 A→B→C: 모두 순위 2, A부터 B·C를 차례로 맞춘다.
    const ArrangeNode chain[] = {MakeNode(ArrangeA, 0, 0, 50, 50),
                                 MakeNode(ArrangeB, 100, 70, 50, 50),
                                 MakeNode(ArrangeC, 200, -40, 50, 50)};
    const ArrangeLink chainLinks[] = {{ArrangeA, 20.0f, ArrangeB, 10.0f},
                                      {ArrangeB, 30.0f, ArrangeC, 5.0f}};
    REQUIRE(StraightenConnections(chain, chainLinks, {}, allocator, moved));
    CHECK(FinalPosition(chain, moved, ArrangeB).y == 10.0f);
    CHECK(FinalPosition(chain, moved, ArrangeC).y == 35.0f);
    CHECK(FindMoved(moved, ArrangeA) == nullptr);

    // 가지: C(id 3)가 순위 2라 먼저 — 출력 상대 A·B를 맞춘다.
    const ArrangeNode fan[] = {MakeNode(ArrangeA, 100, 0, 50, 50),
                               MakeNode(ArrangeB, 100, 300, 50, 50),
                               MakeNode(ArrangeC, 0, 100, 50, 50)};
    const ArrangeLink fanLinks[] = {{ArrangeC, 10.0f, ArrangeA, 10.0f},
                                    {ArrangeC, 30.0f, ArrangeB, 10.0f}};
    REQUIRE(StraightenConnections(fan, fanLinks, {}, allocator, moved));
    CHECK(FinalPosition(fan, moved, ArrangeA).y == 100.0f);
    CHECK(FinalPosition(fan, moved, ArrangeB).y == 120.0f);
    CHECK(FindMoved(moved, ArrangeC) == nullptr);

    // 순환 A→B→A는 끝난다(방문한 노드는 다시 옮기지 않는다).
    const ArrangeLink loop[] = {{ArrangeA, 20.0f, ArrangeB, 10.0f},
                                {ArrangeB, 20.0f, ArrangeA, 10.0f}};
    REQUIRE(StraightenConnections(chain, loop, {}, allocator, moved));
    CHECK(moved.Size() == 1);
}

TEST(GraphArrange_StraightenAnchorAndInputOrder) {
    SystemAllocator allocator;
    Array<ArrangedPosition> moved(allocator);
    const ArrangeNode nodes[] = {MakeNode(ArrangeA, 0, 0, 50, 50),
                                 MakeNode(ArrangeB, 100, 100, 50, 50),
                                 MakeNode(ArrangeC, 100, 200, 50, 50)};
    const ArrangeLink links[] = {{ArrangeA, 20.0f, ArrangeB, 10.0f}};

    // anchor B는 그대로이고 상대 A가 움직인다(id 순이면 B가 움직였을 연결).
    REQUIRE(StraightenConnections(nodes, links, Optional<Guid>(ArrangeB), allocator, moved));
    REQUIRE(moved.Size() == 1);
    CHECK(moved[0].node == ArrangeA && moved[0].position.y == 90.0f);

    const ArrangeLink outside[] = {{ArrangeA, 20.0f, ArrangeB, 10.0f},
                                   {ArrangeA, 20.0f, ArrangeC, 10.0f}};
    const Result<void> rejected =
        StraightenConnections(nodes, outside, Optional<Guid>(ArrangeB), allocator, moved);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
    const Result<void> missing =
        StraightenConnections(nodes, links, Optional<Guid>(ArrangeMissing), allocator, moved);
    CHECK(!missing && missing.Error() == ErrorCode::InvalidArgument);

    // 입력 순서를 바꿔도 같은 결과다.
    const ArrangeLink many[] = {{ArrangeA, 20.0f, ArrangeB, 10.0f},
                                {ArrangeA, 40.0f, ArrangeC, 5.0f},
                                {ArrangeB, 30.0f, ArrangeC, 15.0f}};
    const ArrangeLink manyReversed[] = {many[2], many[1], many[0]};
    const ArrangeNode nodesReversed[] = {nodes[2], nodes[1], nodes[0]};
    Array<ArrangedPosition> other(allocator);
    REQUIRE(StraightenConnections(nodes, many, {}, allocator, moved));
    REQUIRE(StraightenConnections(nodesReversed, manyReversed, {}, allocator, other));
    for (const ArrangeNode& node : nodes) {
        const Vec2 left = FinalPosition(nodes, moved, node.node);
        const Vec2 right = FinalPosition(nodesReversed, other, node.node);
        CHECK(left.x == right.x && left.y == right.y);
    }
}

TEST(GraphArrange_InputErrors) {
    SystemAllocator allocator;
    Array<ArrangedPosition> moved(allocator);
    const float nan = MakeNaN();
    const ArrangeNode duplicate[] = {MakeNode(ArrangeA, 0, 0, 10, 10),
                                     MakeNode(ArrangeA, 5, 5, 10, 10)};
    const ArrangeNode badPosition[] = {MakeNode(ArrangeA, nan, 0, 10, 10),
                                       MakeNode(ArrangeB, 0, 0, 10, 10)};
    const ArrangeNode badSize[] = {MakeNode(ArrangeA, 0, 0, -1, 10),
                                   MakeNode(ArrangeB, 0, 0, 10, 10)};
    const ArrangeNode nanSize[] = {MakeNode(ArrangeA, 0, 0, 10, nan),
                                   MakeNode(ArrangeB, 0, 0, 10, 10)};
    for (Span<const ArrangeNode> nodes :
         {Span<const ArrangeNode>(duplicate), Span<const ArrangeNode>(badPosition),
          Span<const ArrangeNode>(badSize), Span<const ArrangeNode>(nanSize)}) {
        const Result<void> aligned = AlignNodes(nodes, GraphAlignment::Top, {}, allocator, moved);
        CHECK(!aligned && aligned.Error() == ErrorCode::InvalidArgument);
        const Result<void> distributed =
            DistributeNodes(nodes, GraphAxis::Vertical, allocator, moved);
        CHECK(!distributed && distributed.Error() == ErrorCode::InvalidArgument);
        const Result<void> straightened = StraightenConnections(nodes, {}, {}, allocator, moved);
        CHECK(!straightened && straightened.Error() == ErrorCode::InvalidArgument);
    }

    const ArrangeNode nodes[] = {MakeNode(ArrangeA, 0, 0, 10, 10),
                                 MakeNode(ArrangeB, 0, 0, 10, 10)};
    const ArrangeLink missingEnd[] = {{ArrangeA, 0.0f, ArrangeMissing, 0.0f}};
    const ArrangeLink nanPin[] = {{ArrangeA, nan, ArrangeB, 0.0f}};
    const Result<void> missing = StraightenConnections(nodes, missingEnd, {}, allocator, moved);
    CHECK(!missing && missing.Error() == ErrorCode::InvalidArgument);
    const Result<void> pin = StraightenConnections(nodes, nanPin, {}, allocator, moved);
    CHECK(!pin && pin.Error() == ErrorCode::InvalidArgument);
    CHECK(moved.IsEmpty());
}
