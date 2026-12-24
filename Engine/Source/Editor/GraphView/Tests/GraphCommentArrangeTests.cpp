#include "../Private/GraphCommentArrange.h"
#include "GraphCommentTestBench.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 정리 명령이 주석을 다루는 시험이다(Docs/Design/NodeGraph 11.4.12절 GD-V99): 묶음 나누기, 자동
// 배치 뒤 상자 맞추기, 캔버스 정렬·자동 배치.

using namespace rocks;

namespace graph_comment_arrange_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using namespace rocks::editor::test::comment;
using editor::GraphArrangeGroups;
using editor::GraphBoxItem;
using editor::GraphCanvas;

namespace {

constexpr Guid NodeInInner = Id(1);
constexpr Guid NodeInOuter = Id(2);
constexpr Guid NodeOutside = Id(3);
constexpr Guid BoxOuter = Id(10);
constexpr Guid BoxInner = Id(11);
constexpr Guid BoxEmpty = Id(12);
// 상자 비교 허용 오차다(여백 셈이 float 빼기와 더하기를 거친다).
constexpr float BoxTolerance = 0.01f;

GraphBoxItem Item(Guid id, Vec2 low, Vec2 high) noexcept {
    return GraphBoxItem{.id = id, .box = Box2<float>(low, high)};
}

// 큰 주석이 작은 주석과 노드 하나를, 작은 주석이 노드 하나를 담는다. 빈 주석과 노드 하나는 밖이다.
struct ArrangeRuleBench {
    GraphBoxItem nodes[3] = {Item(NodeInInner, {40, 40}, {80, 80}),
                             Item(NodeInOuter, {200, 40}, {240, 80}),
                             Item(NodeOutside, {500, 0}, {540, 40})};
    GraphBoxItem comments[3] = {Item(BoxInner, {30, 20}, {100, 90}),
                                Item(BoxOuter, {10, 0}, {300, 100}),
                                Item(BoxEmpty, {600, 0}, {700, 100})};
    SystemAllocator allocator;
    GraphArrangeGroups groups{allocator};

    bool Group(std::initializer_list<Guid> nodeIds,
               std::initializer_list<Guid> commentIds) noexcept {
        OrderedSet<Guid> chosenNodes(allocator);
        OrderedSet<Guid> chosenComments(allocator);
        for (const Guid& id : nodeIds) {
            if (!chosenNodes.Add(Guid(id))) {
                return false;
            }
        }

        for (const Guid& id : commentIds) {
            if (!chosenComments.Add(Guid(id))) {
                return false;
            }
        }

        return static_cast<bool>(
            editor::GroupGraphArrangeItems(nodes, comments, chosenNodes, chosenComments, groups));
    }

    static bool Same(const Array<Guid>& left, std::initializer_list<Guid> right) noexcept {
        usize index = 0;
        for (const Guid& id : right) {
            if (index >= left.Size() || !(left[index] == id)) {
                return false;
            }

            ++index;
        }

        return index == left.Size();
    }

    bool Follows(Guid member, Guid leader) const noexcept {
        const Guid* found = groups.followers.Find(member);
        return found != nullptr && *found == leader;
    }
};

bool NearBox(const Box2<float>& left, const Box2<float>& right) noexcept {
    return math::Abs(left.min.x - right.min.x) <= BoxTolerance &&
           math::Abs(left.min.y - right.min.y) <= BoxTolerance &&
           math::Abs(left.max.x - right.max.x) <= BoxTolerance &&
           math::Abs(left.max.y - right.max.y) <= BoxTolerance;
}

} // namespace

TEST(GraphView_CommentArrangeGroups) {
    ArrangeRuleBench bench;
    // 고르지 않은 내용도 주석을 따라간다.
    REQUIRE(bench.Group({NodeOutside}, {BoxOuter}));
    CHECK(ArrangeRuleBench::Same(bench.groups.nodes, {NodeOutside}));
    CHECK(ArrangeRuleBench::Same(bench.groups.comments, {BoxOuter}));
    CHECK(bench.Follows(NodeInInner, BoxOuter) && bench.Follows(NodeInOuter, BoxOuter));
    CHECK(bench.Follows(BoxInner, BoxOuter) && !bench.groups.followers.Contains(BoxEmpty));

    // 따로 고른 안쪽 노드와 주석도 가장 바깥 주석을 따라간다.
    REQUIRE(bench.Group({NodeInInner, NodeOutside}, {BoxInner, BoxOuter}));
    CHECK(ArrangeRuleBench::Same(bench.groups.nodes, {NodeOutside}));
    CHECK(ArrangeRuleBench::Same(bench.groups.comments, {BoxOuter}));
    CHECK(bench.Follows(NodeInInner, BoxOuter));

    // 모두 한 주석 안이면 그 주석은 두고 안의 것을 나눈다.
    REQUIRE(bench.Group({NodeInInner, NodeInOuter}, {BoxInner, BoxOuter}));
    CHECK(ArrangeRuleBench::Same(bench.groups.nodes, {NodeInOuter}));
    CHECK(ArrangeRuleBench::Same(bench.groups.comments, {BoxInner}));
    CHECK(bench.Follows(NodeInInner, BoxInner) && !bench.groups.followers.Contains(BoxOuter));

    // 안의 것을 데리고 다니지 않는 주석이면 노드는 스스로 움직인다.
    bench.comments[1].moveContents = false;
    REQUIRE(bench.Group({NodeInOuter}, {BoxOuter}));
    CHECK(ArrangeRuleBench::Same(bench.groups.nodes, {NodeInOuter}));
    CHECK(ArrangeRuleBench::Same(bench.groups.comments, {BoxOuter}));
    CHECK(bench.groups.followers.IsEmpty());

    // 같은 자리에 겹친 둘은 서로를 담지만 끝난다.
    bench.comments[2].box = bench.comments[0].box;
    REQUIRE(bench.Group({}, {BoxInner, BoxEmpty}));
    CHECK(bench.groups.nodes.IsEmpty() && bench.groups.comments.Size() == 1);
}

TEST(GraphView_CommentArrangeRefit) {
    ArrangeRuleBench bench;
    Array<GraphBoxItem> changed(bench.allocator);
    // 움직이지 않으면 바뀌지 않는다.
    REQUIRE(editor::RefitGraphComments(bench.nodes, bench.nodes, bench.comments, changed));
    CHECK(changed.IsEmpty());

    // 안쪽 노드가 왼쪽 아래로 가면 두 상자가 여백을 지키며 따라간다. 빈 주석은 그대로다.
    GraphBoxItem after[3] = {Item(NodeInInner, {-60, 140}, {-20, 180}), bench.nodes[1],
                             bench.nodes[2]};
    REQUIRE(editor::RefitGraphComments(bench.nodes, after, bench.comments, changed));
    REQUIRE(changed.Size() == 2);
    // 여백은 왼쪽 10, 위 20, 오른쪽 20, 아래 10이다.
    CHECK(changed[0].id == BoxInner);
    CHECK(NearBox(changed[0].box, Box2<float>({-70, 120}, {0, 190})));
    // 바깥은 안쪽 상자와 노드를 감싼 것에서 왼쪽 20, 위 20, 오른쪽 60, 아래 10이다.
    CHECK(changed[1].id == BoxOuter);
    CHECK(NearBox(changed[1].box, Box2<float>({-90, 20}, {300, 200})));

    const Result<void> uneven = editor::RefitGraphComments(
        bench.nodes, Span<const GraphBoxItem>(after, 2), bench.comments, changed);
    CHECK(!uneven && uneven.Error() == ErrorCode::InvalidArgument && changed.IsEmpty());
}

// 주석을 노드에 맞추면 안의 것이 함께 간다(undo 하나).
TEST(GraphView_CommentArrangeAlign) {
    CommentBench comment;
    REQUIRE(comment.ok);
    GraphCanvas& canvas = comment.Canvas();
    const Guid nodes[] = {SampleAdd};
    const Guid outer[] = {OuterComment};
    canvas.SetSelection({}, outer);
    CHECK(!canvas.CanAlignSelection() && canvas.CanAutoArrange());
    canvas.SetSelection(nodes, outer);
    CHECK(canvas.CanAlignSelection() && canvas.CanStackSelection());
    CHECK(!canvas.CanDistributeSelection());
    // 안의 노드는 주석을 따라가 하나로 센다. 맞출 짝이 없다.
    const Guid held[] = {SampleParamB};
    canvas.SetSelection(held, outer);
    CHECK(!canvas.CanAlignSelection() && !canvas.CanStackSelection());
    canvas.SetSelection(nodes, outer);
    REQUIRE(canvas.AlignSelection(GraphAlignment::Top, SampleAdd).IsSuccess());
    REQUIRE(comment.bench.Paint());
    const Vec2 shift{0, CommentPlaceAdd.y - OuterPlace.y};
    CHECK(comment.CommentAt(OuterComment, OuterPlace + shift));
    CHECK(comment.CommentAt(InnerComment, InnerPlace + shift));
    CHECK(comment.NodeAt(SampleParamA, CommentPlaceA + shift));
    CHECK(comment.NodeAt(SampleParamB, CommentPlaceB + shift));
    CHECK(comment.NodeAt(SampleAdd, CommentPlaceAdd));
    CHECK(comment.DocumentBox(OuterComment)->Size() == OuterSize);
    REQUIRE(comment.Undo());
    CHECK(comment.CommentAt(OuterComment, OuterPlace) && !comment.model->CanUndo());

    // 주석째 고른 안의 노드 둘은 상자 안에서 맞춘다.
    const Guid inside[] = {SampleParamA, SampleParamB};
    canvas.SetSelection(inside, outer);
    REQUIRE(canvas.AlignSelection(GraphAlignment::Top).IsSuccess());
    CHECK(comment.CommentAt(OuterComment, OuterPlace));
    CHECK(comment.NodeAt(SampleParamB, {CommentPlaceB.x, CommentPlaceA.y}));
    CHECK(comment.NodeAt(SampleParamA, CommentPlaceA));
}

// 소수 자리에서도 노드는 기준과 정확히 같은 자리에 서고(다시 걸면 바꿀 것이 없다), 주석을 옮겨도
// 크기는 그대로다.
TEST(GraphView_CommentArrangeKeepsExactPlaces) {
    constexpr Vec2 Nudge{0.3f, 0.7f};
    CommentBench comment(Nudge);
    REQUIRE(comment.ok);
    GraphCanvas& canvas = comment.Canvas();
    const Guid nodes[] = {SampleAdd, SampleToggle};
    canvas.SetSelection(nodes);
    REQUIRE(canvas.AlignSelection(GraphAlignment::Top, SampleAdd).IsSuccess());
    const Vec2 add = CommentPlaceAdd + Nudge;
    REQUIRE(comment.bench.Paint());
    const Optional<Box2<float>> aligned = canvas.NodeBounds(SampleToggle);
    REQUIRE(aligned);
    CHECK(comment.NodeAt(SampleToggle, {aligned->min.x, add.y}));
    REQUIRE(canvas.AlignSelection(GraphAlignment::Top, SampleAdd).IsSuccess());
    REQUIRE(comment.Undo());
    CHECK(!comment.model->CanUndo());

    const Guid single[] = {SampleAdd};
    const Guid outer[] = {OuterComment};
    canvas.SetSelection(single, outer);
    for (const GraphAlignment alignment :
         {GraphAlignment::Middle, GraphAlignment::Right, GraphAlignment::Bottom}) {
        REQUIRE(canvas.AlignSelection(alignment, SampleAdd).IsSuccess());
        REQUIRE(comment.bench.Paint());
        CHECK(comment.DocumentSize(OuterComment) == OuterSize);
        CHECK(comment.DocumentSize(InnerComment) == InnerSize);
    }
}

TEST(GraphView_CommentArrangeAuto) {
    CommentBench comment;
    REQUIRE(comment.ok);
    GraphCanvas& canvas = comment.Canvas();
    const auto holds = [&canvas](Guid box, Guid node) noexcept {
        const Optional<Box2<float>> outside = canvas.CommentBounds(box);
        const Optional<Box2<float>> inside = canvas.NodeBounds(node);
        return outside && inside && editor::GraphCommentHolds(*outside, *inside);
    };
    REQUIRE(holds(InnerComment, SampleParamA) && holds(OuterComment, SampleParamB));

    // 주석만 골랐으면 안의 노드를 정리한다. 밖의 노드는 그대로다.
    const Guid outer[] = {OuterComment};
    canvas.SetSelection({}, outer);
    REQUIRE(canvas.AutoArrange().IsSuccess());
    REQUIRE(comment.bench.Paint());
    CHECK(comment.NodeAt(SampleAdd, CommentPlaceAdd));
    CHECK(holds(InnerComment, SampleParamA) && holds(OuterComment, SampleParamB));
    while (comment.model->CanUndo()) {
        REQUIRE(comment.Undo());
    }

    // 노드가 하나뿐인 주석은 정리할 것이 없다.
    const Guid inner[] = {InnerComment};
    canvas.SetSelection({}, inner);
    CHECK(!canvas.CanAutoArrange());

    // 전체를 정리해도 노드는 제 상자 안에 있고, 두 번째는 바꿀 것이 없다.
    canvas.ClearSelection();
    REQUIRE(canvas.AutoArrange().IsSuccess());
    REQUIRE(comment.bench.Paint());
    CHECK(comment.model->CanUndo());
    CHECK(holds(InnerComment, SampleParamA) && holds(OuterComment, SampleParamA));
    CHECK(holds(OuterComment, SampleParamB));
    REQUIRE(canvas.AutoArrange().IsSuccess());
    REQUIRE(comment.Undo());
    CHECK(!comment.model->CanUndo());
    CHECK(comment.CommentAt(OuterComment, OuterPlace));
    CHECK(comment.DocumentBox(OuterComment)->Size() == OuterSize);
}

} // namespace graph_comment_arrange_tests_file
