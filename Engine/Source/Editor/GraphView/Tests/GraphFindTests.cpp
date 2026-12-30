#include "GraphCanvasTestBench.h"

#include <Base/InitializerList.h>
#include <GraphView/GraphFindResults.h>
#include <TestSupport/Test.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Text/TextLabel.h>

// 그래프 찾기 시험이다(Docs/Design/NodeGraph 11.4.14절 GD-V112–GD-V119): 검색어 나누기와 견주기,
// 노드·핀·주석·호스트 글, 줄 순서, 고르기·다시 누르기·화살표 키로 가기, 하위 그래프, 지운 것의 줄,
// 결과 없음, 정해진 목록, 모델 바꾸기.

using namespace rocks;

namespace graph_find_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::GraphFindItem;
using editor::GraphFindItemKind;
using editor::GraphFindResults;
using editor::GraphFindSource;
using editor::GraphFindTerms;
using editor::GraphFindText;
using editor::GraphFindWords;
using editor::test::CanvasBench;
using editor::test::GraphViewTestShaper;

namespace {

constexpr Vec2 FindViewport{400, 500};
constexpr StringView FindCommentText = "Roughness Group";
constexpr StringView FindParamName = "Base Tint";
constexpr StringView FindInsideWord = "hidden";

// ParamA에 찾는 글을 주고, 접은 그래프 노드 안에 FindInsideWord가 있다고 답한다.
class NameSource final : public GraphFindSource {
public:
    Result<void> Describe(const GraphReadView&, const Graph&, const GraphNode& node,
                          GraphFindWords& out) noexcept override {
        if (!(node.id == SampleParamA)) {
            return Result<void>::Success();
        }

        if (auto added = out.text.Add(FindParamName); !added) {
            return added;
        }

        return out.text.Add("T_Wood");
    }

    bool MatchesInside(const GraphNode& node, const GraphFindTerms& terms) noexcept override {
        ++insideQuestions;
        return node.id == SampleCollapsedNode && terms.Count() == 1 &&
               terms.Term(0) == FindInsideWord;
    }

    uint32 insideQuestions = 0;
};

struct FindBench {
    FindBench() noexcept : app(bench.env.allocator) {
        ok = Setup();
    }

    bool Setup() noexcept {
        if (!bench.sample.layout.graphs[0].comments[0].text.TryAssign(FindCommentText) ||
            !bench.Make()) {
            return false;
        }

        Allocator& allocator = bench.env.allocator;
        auto made = SharedPtr<GraphFindResults>::TryMake(allocator, allocator,
                                                         SharedPtr<ui::TextShaper>(bench.shaper));
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!made || !overlay || !made.Value()->Initialize() ||
            !made.Value()->Connect(bench.canvas) || !overlay.Value()->TryAddChild(made.Value())) {
            return false;
        }

        results = made.Value();
        root = overlay.Value();
        app.SetRoot(root);
        return Paint();
    }

    bool Paint() noexcept {
        return bench.Paint() &&
               static_cast<bool>(app.UpdatePaintCache(ui::Geometry::Root(FindViewport, {}), 1));
    }

    bool Search(StringView text) noexcept {
        return results->Search(text) && Paint();
    }

    usize Count() const noexcept {
        return results->Items().Size();
    }

    bool ItemIs(usize index, Guid id) const noexcept {
        return index < Count() && results->Items()[index].id == id;
    }

    bool ClickRow(usize row) noexcept {
        if (row >= results->Tree()->RowCount()) {
            return false;
        }

        const ui::Geometry& geometry = results->Tree()->ChildAt(row)->GetGeometry();
        const Vec2 at = geometry.render.Apply(geometry.size * 0.5f);
        return app.RoutePointer({ui::PointerEventType::Down, at}) &&
               app.RoutePointer({ui::PointerEventType::Up, at}) && Paint();
    }

    CanvasBench bench;
    SharedPtr<GraphFindResults> results;
    SharedPtr<ui::Overlay> root;
    ui::Application app;
    bool ok = false;
};

// element 아래(자기 포함)에 보이는 글이 text인 글자가 있는지다.
bool ShowsText(const ui::Element& element, StringView text) noexcept {
    if (element.GetVisibility() == ui::Visibility::Collapsed) {
        return false;
    }

    if (element.IsA<ui::TextLabel>() &&
        ui::StaticElementCast<ui::TextLabel>(element).GetText() == text) {
        return true;
    }

    for (usize index = 0; index < element.ChildCount(); ++index) {
        if (ShowsText(*element.ChildAt(index), text)) {
            return true;
        }
    }

    return false;
}

} // namespace

// 공백으로 나누고, 따옴표 안은 한 낱말이다. 견주는 글의 공백과 대소문자는 가리지 않고, 두 조각에
// 걸친 글은 맞지 않는다.
TEST(GraphView_FindTerms) {
    SystemAllocator allocator;
    GraphFindTerms terms(allocator);
    REQUIRE(terms.Parse("  "));
    CHECK(terms.IsEmpty());
    REQUIRE(terms.Parse("\"\" \" \""));
    CHECK(terms.IsEmpty());

    REQUIRE(terms.Parse("Color  base"));
    REQUIRE(terms.Count() == 2);
    CHECK(terms.Term(0) == "color" && terms.Term(1) == "base");
    GraphFindText text(allocator);
    CHECK(!terms.Matches(text));
    REQUIRE(text.Add("Base Color"));
    CHECK(terms.Matches(text));

    REQUIRE(terms.Parse("\"base color\" 0.5"));
    REQUIRE(terms.Count() == 2);
    CHECK(terms.Term(0) == "basecolor");
    CHECK(!terms.Matches(text));
    REQUIRE(text.Add("0.5"));
    CHECK(terms.Matches(text));

    REQUIRE(terms.Parse("color0.5"));
    CHECK(!terms.Matches(text));

    REQUIRE(terms.Parse("기본"));
    text.Clear();
    REQUIRE(text.Add("기본 색"));
    CHECK(terms.Matches(text));

    REQUIRE(terms.Parse("o"));
    Array<ui::TextByteRange> ranges(allocator);
    REQUIRE(terms.Highlights("Color Out", ranges));
    CHECK(ranges.Size() == 3);
}

// 노드는 모든 그래프에서 제목과 종류 이름으로 찾고, 제목이 같으면 왼쪽이 먼저다. 맞은 핀은 노드
// 아래 줄이다.
TEST(GraphView_FindNodesAndPins) {
    FindBench bench;
    REQUIRE(bench.ok);
    CHECK(bench.Count() == 0 && !bench.results->ShowsNoResults());

    REQUIRE(bench.Search("ADD"));
    REQUIRE(bench.Count() == 3);
    CHECK(bench.ItemIs(0, SampleAdd) && bench.ItemIs(1, SampleDefaults) &&
          bench.ItemIs(2, SampleInner));
    CHECK(bench.results->Items()[2].graph == SampleCollapsed);
    CHECK(bench.results->Items()[0].pins.IsEmpty());

    REQUIRE(bench.Search("result"));
    bool found = false;
    for (const GraphFindItem& item : bench.results->Items()) {
        REQUIRE(item.pins.Size() == 1);
        CHECK(item.pins[0].key == bench.bench.env.pinResult &&
              item.pins[0].direction == PinDirection::Output);
        found = found || item.id == SampleAdd;
    }

    CHECK(found);
    // 모두 펼쳐 핀 줄이 노드 줄 바로 아래에 있다.
    CHECK(bench.results->Tree()->RowCount() == bench.Count() * 2);
    CHECK(ShowsText(*bench.results->Tree()->ChildAt(1), "Result"));

    // 두 낱말이 한 핀에 모두 있어야 한다.
    REQUIRE(bench.Search("add result"));
    CHECK(bench.Count() == 0 && bench.results->ShowsNoResults());
}

// 노드에 제 제목이 있으면 종류의 이름을 뒤에 붙이고, 제목·설명 줄·종류의 이름으로 모두 찾는다.
TEST(GraphView_FindTypeNames) {
    FindBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.Search("add"));
    CHECK(bench.results->Items()[0].typeName.IsEmpty());
    CHECK(ShowsText(*bench.results->Tree()->ChildAt(0), "Add"));

    bench.bench.env.schema.nodeTitle = "Gloss";
    bench.bench.env.schema.nodeDetails = "Param (0.5)";
    REQUIRE(bench.Search("add"));
    REQUIRE(bench.Count() == 3);
    CHECK(ShowsText(*bench.results->Tree()->ChildAt(0), "Gloss - Add"));
    REQUIRE(bench.Search("gloss"));
    CHECK(bench.Count() > 3);
    REQUIRE(bench.Search("\"param (0.5)\" add"));
    CHECK(bench.Count() == 3);
}

// 숨긴 말풍선의 글도 찾고, 줄에는 한 줄로 보인다. 값만 바꾸면 줄이 그대로다.
TEST(GraphView_FindBubble) {
    FindBench bench;
    REQUIRE(bench.ok);
    for (NodeLayout& node : bench.bench.sample.layout.graphs[0].nodes) {
        if (node.node == SampleParamB) {
            REQUIRE(node.bubble.TryAssign("fix this\r\n\tlater"));
            node.bubbleVisible = false;
        }
    }

    REQUIRE(bench.Search("\"fix this\" later"));
    REQUIRE(bench.Count() == 1 && bench.ItemIs(0, SampleParamB));
    CHECK(ShowsText(*bench.results->Tree()->ChildAt(0), "Node Comment:[fix this later]"));
}

// 주석은 글로 찾고, 가면 상자가 가운데에 오고 골라진다.
TEST(GraphView_FindComment) {
    FindBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.Search("roughness group"));
    REQUIRE(bench.Count() == 1);
    CHECK(bench.results->Items()[0].kind == GraphFindItemKind::Comment);
    CHECK(ShowsText(*bench.results->Tree()->ChildAt(0), FindCommentText));
    REQUIRE(bench.ClickRow(0));
    CHECK(bench.bench.canvas->IsCommentSelected(SampleComment));
    CHECK(bench.bench.canvas->Selection().IsEmpty());
    const Optional<Box2<float>> box = bench.bench.canvas->CommentBounds(SampleComment);
    REQUIRE(box);
    const Vec2 center = bench.bench.canvas->View().GraphToPanel(box->Center());
    CHECK(math::Abs(center.x - editor::test::CanvasViewport.x * 0.5f) < 1.0f);
    CHECK(math::Abs(center.y - editor::test::CanvasViewport.y * 0.5f) < 1.0f);

    CHECK(!bench.bench.canvas->ShowComment(SampleMain, SampleAdd));
    CHECK(!bench.bench.canvas->ShowComment(SampleComment, SampleComment));
}

// 줄을 누르면 그 노드로 가고, 다시 눌러도 간다. 핀 줄은 그 핀의 노드로, 하위 그래프의 줄은 그
// 그래프로 간다. 화살표 키로 옮겨도 간다.
TEST(GraphView_FindRevealsRows) {
    FindBench bench;
    REQUIRE(bench.ok);
    editor::GraphCanvas& canvas = *bench.bench.canvas;
    REQUIRE(bench.Search("add"));
    REQUIRE(bench.ClickRow(0));
    CHECK(canvas.IsSelected(SampleAdd) && canvas.Selection().Count() == 1);
    canvas.ClearSelection();
    REQUIRE(bench.ClickRow(0));
    CHECK(canvas.IsSelected(SampleAdd));

    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Down)));
    REQUIRE(bench.Paint());
    CHECK(canvas.IsSelected(SampleDefaults));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Down)));
    REQUIRE(bench.Paint());
    CHECK(canvas.Graph() == SampleCollapsed && canvas.IsSelected(SampleInner));

    REQUIRE(bench.Search("result"));
    CHECK(!bench.results->Tree()->SelectedKey());
    usize row = 0;
    while (row < bench.Count() && !bench.ItemIs(row, SampleAdd)) {
        ++row;
    }

    REQUIRE(bench.ClickRow(row * 2 + 1));
    CHECK(canvas.Graph() == SampleMain && canvas.IsSelected(SampleAdd));
}

// 지운 노드의 줄은 빠지고 남은 줄의 키는 그대로다. 되돌려도 다시 넣지 않는다.
TEST(GraphView_FindPrunesRemovedItems) {
    FindBench bench;
    REQUIRE(bench.ok);
    editor::GraphCanvas& canvas = *bench.bench.canvas;
    REQUIRE(bench.Search("add"));
    REQUIRE(bench.ClickRow(1));
    const Optional<uint64> kept = bench.results->Tree()->SelectedKey();
    REQUIRE(kept);

    const Guid removed[] = {SampleAdd};
    canvas.SetSelection(removed);
    REQUIRE(canvas.DeleteSelection().IsSuccess());
    REQUIRE(bench.Paint());
    REQUIRE(bench.Count() == 2);
    CHECK(bench.ItemIs(0, SampleDefaults) && bench.ItemIs(1, SampleInner));
    CHECK(bench.results->Tree()->SelectedKey() == kept);
    REQUIRE(bench.ClickRow(0));
    CHECK(canvas.IsSelected(SampleDefaults));

    REQUIRE(bench.bench.model->Undo().IsSuccess());
    REQUIRE(bench.Paint());
    CHECK(bench.Count() == 2);
    REQUIRE(bench.Search("add"));
    CHECK(bench.Count() == 3);

    // 고른 줄이 지워지면 고름도 없다. 주석도 빠진다.
    REQUIRE(bench.Search("group"));
    REQUIRE(bench.ClickRow(0));
    REQUIRE(canvas.DeleteSelection().IsSuccess());
    REQUIRE(bench.Paint());
    CHECK(bench.Count() == 0 && !bench.results->Tree()->SelectedKey());
    CHECK(!bench.results->ShowsNoResults());
}

// 호스트가 준 글로도 찾는다. 다른 그래프 안에서 맞으면 그렇다고
// 적는다. 노드가 스스로 맞으면 안을 묻지 않는다.
TEST(GraphView_FindSourceWords) {
    FindBench bench;
    REQUIRE(bench.ok);
    NameSource source;
    bench.results->SetSource(&source);
    REQUIRE(bench.Search("\"base tint\""));
    REQUIRE(bench.Count() == 1);
    REQUIRE(bench.ItemIs(0, SampleParamA));
    CHECK(!bench.results->Items()[0].inside);
    REQUIRE(bench.Search("t_wood"));
    CHECK(bench.Count() == 1 && bench.ItemIs(0, SampleParamA));

    REQUIRE(bench.Search(FindInsideWord));
    REQUIRE(bench.Count() == 1);
    CHECK(bench.ItemIs(0, SampleCollapsedNode) && bench.results->Items()[0].inside);

    source.insideQuestions = 0;
    REQUIRE(bench.Search("test"));
    const uint32 nodes = static_cast<uint32>(bench.bench.sample.Main().nodes.Size());
    CHECK(source.insideQuestions < nodes);
    bench.results->SetSource(nullptr);
    REQUIRE(bench.Search("t_wood"));
    CHECK(bench.Count() == 0);
}

// 검색 칸은 Enter를 눌렀을 때 찾는다. 빈 검색은 목록을 비우고, 맞는 것이 없으면 고를 수 없는 한
// 줄이다. 정해진 목록은 검색 칸을 비운다.
TEST(GraphView_FindSearchFieldAndList) {
    FindBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.app.SetFocus(0, bench.results));
    for (const char character : {'a', 'd', 'd'}) {
        REQUIRE(bench.app.RouteKey(0, input::InputEvent::Text(static_cast<uint32>(character))));
    }

    REQUIRE(bench.Paint());
    CHECK(bench.results->SearchField()->GetText() == "add" && bench.Count() == 0);
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter)));
    REQUIRE(bench.Paint());
    CHECK(bench.Count() == 3);

    REQUIRE(bench.Search("nothing like this"));
    CHECK(bench.results->ShowsNoResults() && bench.results->Tree()->RowCount() == 0);
    CHECK(ShowsText(*bench.results, "No Results found"));
    REQUIRE(bench.Search(""));
    CHECK(!bench.results->ShowsNoResults());

    const Guid listed[] = {SampleToggle, SampleInner, Id(999)};
    REQUIRE(bench.Search("add"));
    REQUIRE(bench.results->ShowNodes(listed));
    REQUIRE(bench.Paint());
    CHECK(bench.Count() == 2 && bench.results->SearchField()->GetText().IsEmpty());
    REQUIRE(bench.results->ShowNodes({}));
    CHECK(bench.Count() == 2);
}

// 모델을 바꾸면 결과를 비우고, 연결을 떼면 찾을 수 없다.
TEST(GraphView_FindFollowsModel) {
    FindBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.Search("add"));
    REQUIRE(bench.results->Connect(bench.bench.canvas));
    CHECK(bench.Count() == 3);
    REQUIRE(bench.bench.canvas->SetModel({}));
    REQUIRE(bench.results->Connect(bench.bench.canvas));
    CHECK(bench.Count() == 0);
    CHECK(bench.results->Search("add").Error() == ErrorCode::NotReady);

    REQUIRE(bench.bench.canvas->SetModel(SharedPtr<editor::GraphViewModel>(bench.bench.model)));
    REQUIRE(bench.results->Connect(bench.bench.canvas));
    REQUIRE(bench.Search("add"));
    CHECK(bench.Count() == 3);
    REQUIRE(bench.results->Connect({}));
    CHECK(bench.Count() == 0 && !bench.results->Search("add"));
}

} // namespace graph_find_tests_file
