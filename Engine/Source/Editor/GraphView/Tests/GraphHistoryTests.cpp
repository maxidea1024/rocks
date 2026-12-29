#include "../../../Runtime/NodeGraph/Tests/NodeGraphTestSupport.h"

#include <GraphView/GraphHistory.h>
#include <TestSupport/Test.h>

// 지나온 길 자료의 시험이다(Docs/Design/NodeGraph 11.4.20절 GD-V154).

using namespace rocks;

namespace graph_history_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::GraphHistory;
using editor::GraphHistoryDirection;
using editor::GraphViewTransform;
using editor::MaxGraphHistoryEntries;

namespace {

constexpr Guid PlaceOne = Id(501);
constexpr Guid PlaceTwo = Id(502);
constexpr Guid PlaceThree = Id(503);
constexpr GraphViewTransform SeenView{{120, 40}, 7};

struct HistoryBench {
    HistoryBench() noexcept : document(allocator), history(allocator) {
        ok = Add(PlaceOne) && Add(PlaceTwo) && Add(PlaceThree);
    }

    bool Add(Guid id) noexcept {
        auto graph = document.graphs.TryEmplaceBack(allocator);
        if (!graph) {
            return false;
        }

        graph.Value()->id = id;
        return true;
    }

    // 마지막에 더한 그래프를 뺀다.
    void RemoveLast() noexcept {
        (void)document.graphs.TryRemoveAt(document.graphs.Size() - 1, 1);
    }

    bool OpenAll() noexcept {
        return history.Open(PlaceOne) && history.Open(PlaceTwo) && history.Open(PlaceThree);
    }

    bool Step(GraphHistoryDirection direction) noexcept {
        const Optional<usize> at = history.Find(document, direction);
        return at && history.MoveTo(*at);
    }

    bool IsAt(Guid graph) const noexcept {
        return history.Current() != nullptr && history.Current()->graph == graph;
    }

    SystemAllocator allocator;
    GraphDocument document;
    GraphHistory history;
    bool ok = false;
};

} // namespace

TEST(GraphView_HistoryOpensAndSteps) {
    HistoryBench test;
    REQUIRE(test.ok);
    CHECK(test.history.Current() == nullptr);
    CHECK(!test.history.Find(test.document, GraphHistoryDirection::Back));
    CHECK(!test.history.MoveTo(0));

    REQUIRE(test.OpenAll());
    // 지금 그래프를 다시 열어도 늘지 않는다.
    REQUIRE(test.history.Open(PlaceThree));
    CHECK(test.history.Entries().Size() == 3u && test.IsAt(PlaceThree));
    CHECK(!test.history.Find(test.document, GraphHistoryDirection::Forward));

    CHECK(test.Step(GraphHistoryDirection::Back) && test.IsAt(PlaceTwo));
    CHECK(test.Step(GraphHistoryDirection::Back) && test.IsAt(PlaceOne));
    CHECK(!test.Step(GraphHistoryDirection::Back) && test.IsAt(PlaceOne));
    CHECK(test.Step(GraphHistoryDirection::Forward) && test.IsAt(PlaceTwo));

    // 뒤로 간 자리에서 새로 열면 앞쪽을 버린다.
    REQUIRE(test.history.Open(PlaceOne));
    CHECK(test.history.Entries().Size() == 3u && test.history.CurrentIndex() == 2u);
    CHECK(!test.history.Find(test.document, GraphHistoryDirection::Forward));

    test.history.Clear();
    CHECK(test.history.Entries().IsEmpty() && test.history.Current() == nullptr);
}

TEST(GraphView_HistoryKeepsViews) {
    HistoryBench test;
    REQUIRE(test.ok && test.OpenAll());
    // 지금 자리의 그래프가 아니면 적지 않는다.
    test.history.StoreView(PlaceTwo, SeenView);
    CHECK(!test.history.Current()->view);
    test.history.StoreView(PlaceThree, SeenView);
    REQUIRE(test.Step(GraphHistoryDirection::Back));
    CHECK(!test.history.Current()->view);
    REQUIRE(test.Step(GraphHistoryDirection::Forward));
    REQUIRE(test.history.Current()->view.HasValue());
    CHECK(*test.history.Current()->view == SeenView);

    // 사라진 그래프의 보기는 대신한 그래프의 것이 아니다.
    REQUIRE(test.history.ReplaceCurrent(PlaceOne));
    CHECK(test.IsAt(PlaceOne) && !test.history.Current()->view);
    CHECK(test.history.Entries().Size() == 3u);
}

TEST(GraphView_HistoryDropsTheOldest) {
    HistoryBench test;
    REQUIRE(test.ok && test.history.Open(PlaceThree));
    for (usize index = 1; index < MaxGraphHistoryEntries; ++index) {
        REQUIRE(test.history.Open(index % 2 == 0 ? PlaceOne : PlaceTwo));
    }

    CHECK(test.history.Entries().Size() == MaxGraphHistoryEntries);
    CHECK(test.history.Entries()[0].graph == PlaceThree);
    REQUIRE(test.history.Open(PlaceThree));
    CHECK(test.history.Entries().Size() == MaxGraphHistoryEntries);
    CHECK(test.history.Entries()[0].graph == PlaceTwo);
    CHECK(test.history.CurrentIndex() == MaxGraphHistoryEntries - 1);
}

// 문서에 없는 그래프는 건너뛰고, 돌아오면 다시 간다. 지금과 같은 그래프도 건너뛴다.
TEST(GraphView_HistorySkipsMissingGraphs) {
    HistoryBench test;
    REQUIRE(test.ok);
    REQUIRE(test.history.Open(PlaceOne) && test.history.Open(PlaceThree) &&
            test.history.Open(PlaceTwo));
    test.RemoveLast();
    Array<usize> places(test.allocator);
    REQUIRE(test.history.Collect(test.document, GraphHistoryDirection::Back, places));
    CHECK(places.Size() == 1u && places[0] == 0u);

    REQUIRE(test.Add(PlaceThree));
    REQUIRE(test.history.Collect(test.document, GraphHistoryDirection::Back, places));
    REQUIRE(places.Size() == 2u);
    CHECK(places[0] == 1u && places[1] == 0u);

    // 보던 그래프가 사라져 앞 그래프로 돌아간 자리다. 뒤로가 같은 그래프로 가지 않는다.
    REQUIRE(test.history.ReplaceCurrent(PlaceThree));
    REQUIRE(test.history.Collect(test.document, GraphHistoryDirection::Back, places));
    CHECK(places.Size() == 1u && places[0] == 0u);
}

} // namespace graph_history_tests_file
