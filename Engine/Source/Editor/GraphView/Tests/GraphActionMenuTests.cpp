#include "GraphViewTestShaper.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <GraphView/GraphActionMenu.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Lists/TreeView.h>

// 노드 생성 메뉴 Element 시험이다(Docs/Design/NodeGraph 11.4.7절 GD-V46·GD-V47·GD-V49): 정렬·분류
// 나무, 검색 → 펼침·최고 점수 고름·같은 점수는 앞 항목, 위·아래 이동과 끝 멈춤, Enter·잎 하나
// Enter, 잎 누름 실행·분류 누름 펼침, 검색 지우면 고름 없음, tooltip, 일치 강조.

using namespace rocks;

namespace graph_action_menu_tests_file {

using editor::GraphActionMenu;
using editor::test::GraphViewTestShaper;
using nodegraph::GraphActionEntry;
using nodegraph::GraphActionKind;

constexpr Vec2 MenuViewport{600, 500};

GraphActionEntry MenuEntry(StringView name, StringView category, StringView keywords = {},
                           StringView tooltip = {}) noexcept {
    GraphActionEntry entry;
    entry.displayName = name;
    entry.category = category;
    entry.keywords = keywords;
    entry.tooltip = tooltip;
    return entry;
}

// 메뉴 하나를 Overlay 루트에 두고 그린다(행·초점·키가 실제 길로 돈다).
struct MenuBench {
    explicit MenuBench(Span<const GraphActionEntry> entries) noexcept : app(allocator) {
        ok = Setup(entries);
    }

    bool Setup(Span<const GraphActionEntry> entries) noexcept {
        auto shaper = SharedPtr<GraphViewTestShaper>::TryMake(allocator, allocator);
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!shaper || !overlay) {
            return false;
        }

        auto made = SharedPtr<GraphActionMenu>::TryMake(
            allocator, allocator, SharedPtr<ui::TextShaper>(shaper.Value()), ui::Platform{});
        if (!made) {
            return false;
        }

        menu = made.Value();
        root = overlay.Value();
        auto ready = menu->Initialize(entries, GraphActionMenu::ChooseHandler::CreateLambda(
                                                   [this](const GraphActionEntry& entry) noexcept {
                                                       ++chosen;
                                                       chosenName = entry.displayName;
                                                   }));
        if (!ready || !root->TryAddChild(menu)) {
            return false;
        }

        app.SetRoot(root);
        return Paint();
    }

    bool Paint() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(ui::Geometry::Root(MenuViewport, {}), 1));
    }

    bool Search(StringView text) noexcept {
        return menu->SetSearch(text) && Paint();
    }

    Array<usize> Visible() noexcept {
        Array<usize> out(allocator);
        (void)menu->VisibleEntries(out);
        return out;
    }

    bool VisibleIs(std::initializer_list<usize> expected) noexcept {
        const Array<usize> shown = Visible();
        if (shown.Size() != expected.size()) {
            return false;
        }

        usize index = 0;
        for (const usize value : expected) {
            if (shown[index++] != value) {
                return false;
            }
        }

        return true;
    }

    // 정렬한 항목 중 이름이 name인 첫 번호다.
    Optional<usize> Find(StringView name) const noexcept {
        for (usize index = 0; index < menu->EntryCount(); ++index) {
            if (menu->EntryAt(index).displayName == name) {
                return index;
            }
        }

        return {};
    }

    bool SelectedIs(StringView name) const noexcept {
        const Optional<usize> selected = menu->SelectedEntry();
        return selected && menu->EntryAt(*selected).displayName == name;
    }

    bool Key(input::Key key) noexcept {
        return static_cast<bool>(app.RouteKey(0, input::InputEvent::KeyDown(key))) && Paint();
    }

    // 지금 만든 행 가운데 label 행의 창 점이다(없으면 비었다).
    Optional<Vec2> RowPoint(StringView label) const noexcept {
        ui::TreeView& tree = *menu->Tree();
        for (usize row = 0; row < tree.RowCount(); ++row) {
            const ui::TableItem item = tree.ItemAtRow(row);
            if (menu->KeyLabel(item.key) != label) {
                continue;
            }

            const ui::Element* element = tree.ChildAt(row);
            if (element == nullptr) {
                return {};
            }

            const ui::Geometry& geometry = element->GetGeometry();
            return geometry.render.Apply(geometry.size * 0.5f);
        }

        return {};
    }

    const ui::Element* Row(StringView label) const noexcept {
        ui::TreeView& tree = *menu->Tree();
        for (usize row = 0; row < tree.RowCount(); ++row) {
            if (menu->KeyLabel(tree.ItemAtRow(row).key) == label) {
                return tree.ChildAt(row);
            }
        }

        return nullptr;
    }

    bool Click(Vec2 at) noexcept {
        ui::PointerEvent down{ui::PointerEventType::Down, at};
        down.button = input::MouseButton::Left;
        ui::PointerEvent up{ui::PointerEventType::Up, at};
        up.button = input::MouseButton::Left;
        return app.RoutePointer(down) && app.RoutePointer(up) && Paint();
    }

    SystemAllocator allocator;
    SharedPtr<GraphActionMenu> menu;
    SharedPtr<ui::Overlay> root;
    ui::Application app;
    uint32 chosen = 0;
    StringView chosenName;
    bool ok = false;
};

// 정렬 뒤 번호: 0 Output(분류 없음), 1 Constant(Constants), 2 Constant Clamp(Macros), 3 Add,
// 4 Clamp, 5 Multiply(Math), 6 Sin(Math| Trig — 조각 앞뒤 공백은 나무에서 지운다).
const GraphActionEntry SampleEntries[] = {
    MenuEntry("Multiply", "Math", "times product"),
    MenuEntry("Clamp", "Math", "limit", "Limits In to at most Max."),
    MenuEntry("Sin", "Math| Trig "),
    MenuEntry("Add", "Math"),
    MenuEntry("Constant", "Constants"),
    MenuEntry("Output", ""),
    MenuEntry("Constant Clamp", "Macros", "macro pair"),
};

TEST(GraphView_ActionMenuSortAndTree) {
    MenuBench bench(SampleEntries);
    REQUIRE(bench.ok);
    GraphActionMenu& menu = *bench.menu;
    REQUIRE(menu.EntryCount() == 7);
    CHECK(menu.EntryAt(0).displayName == "Output");
    CHECK(menu.EntryAt(1).displayName == "Constant");
    CHECK(menu.EntryAt(2).displayName == "Constant Clamp");
    CHECK(menu.EntryAt(3).displayName == "Add");
    CHECK(menu.EntryAt(6).displayName == "Sin");
    CHECK(menu.EntryAt(99).displayName.IsEmpty());

    // 뿌리: 분류(이름순)가 항목보다 먼저다. Math 아래도 분류 Trig가 먼저다(조각은 앞뒤 공백을
    // 지운다).
    REQUIRE(menu.ChildCount(0) == 4);
    CHECK(menu.KeyLabel(menu.ChildKey(0, 0)) == "Constants");
    CHECK(menu.KeyLabel(menu.ChildKey(0, 1)) == "Macros");
    const uint64 math = menu.ChildKey(0, 2);
    CHECK(menu.KeyLabel(math) == "Math");
    CHECK(menu.IsCategoryKey(math));
    CHECK(menu.KeyLabel(menu.ChildKey(0, 3)) == "Output");
    CHECK(!menu.IsCategoryKey(menu.ChildKey(0, 3)));
    REQUIRE(menu.ChildCount(math) == 4);
    CHECK(menu.KeyLabel(menu.ChildKey(math, 0)) == "Trig");
    CHECK(menu.KeyLabel(menu.ChildKey(math, 1)) == "Add");
    CHECK(menu.KeyLabel(menu.ChildKey(math, 3)) == "Multiply");
    CHECK(menu.ChildKey(math, 9) == 0);

    // 항목이 10개 미만이면 검색어가 없어도 모두 펼친다. 검색어가 없으면 고른 항목이 없다.
    CHECK(menu.ShownEntryCount() == 7);
    CHECK(bench.VisibleIs({1, 2, 6, 3, 4, 5, 0}));
    CHECK(!menu.SelectedEntry());
    CHECK(!menu.Confirm());
    CHECK(bench.chosen == 0);
}

TEST(GraphView_ActionMenuGroupingFirst) {
    // grouping이 분류·잎 구분보다 먼저다(UE AlphabeticalNodeCompare): grouping 1인 뿌리 잎이
    // grouping 0인 분류보다 위다. 분류의 grouping은 그 안 항목의 최대값이다.
    GraphActionEntry promote = MenuEntry("Promote", "");
    promote.grouping = 1;
    GraphActionEntry ranked = MenuEntry("Ranked", "Zeta");
    ranked.grouping = 2;
    const GraphActionEntry entries[] = {MenuEntry("Add", "Math"), promote, ranked,
                                        MenuEntry("Bare", "")};
    MenuBench bench(entries);
    REQUIRE(bench.ok);
    GraphActionMenu& menu = *bench.menu;
    REQUIRE(menu.ChildCount(0) == 4);
    CHECK(menu.KeyLabel(menu.ChildKey(0, 0)) == "Zeta");
    CHECK(menu.KeyLabel(menu.ChildKey(0, 1)) == "Promote");
    CHECK(menu.KeyLabel(menu.ChildKey(0, 2)) == "Math");
    CHECK(menu.KeyLabel(menu.ChildKey(0, 3)) == "Bare");
}

TEST(GraphView_ActionMenuCollapsedWhenLarge) {
    // 10개 이상이고 검색어가 없으면 분류는 접힌 채다(뿌리 잎만 보인다).
    const GraphActionEntry many[] = {MenuEntry("A0", "Group"), MenuEntry("A1", "Group"),
                                     MenuEntry("A2", "Group"), MenuEntry("A3", "Group"),
                                     MenuEntry("A4", "Group"), MenuEntry("A5", "Group"),
                                     MenuEntry("A6", "Group"), MenuEntry("A7", "Group"),
                                     MenuEntry("A8", "Group"), MenuEntry("Top", "")};
    MenuBench bench(many);
    REQUIRE(bench.ok);
    CHECK(bench.menu->ShownEntryCount() == 10);
    CHECK(bench.VisibleIs({0}));
    // 검색어가 생기면 펼친다.
    REQUIRE(bench.Search("a"));
    CHECK(bench.menu->ShownEntryCount() == 9);
    CHECK(bench.Visible().Size() == 9);
}

TEST(GraphView_ActionMenuSearchSelectsBest) {
    MenuBench bench(SampleEntries);
    REQUIRE(bench.ok);
    GraphActionMenu& menu = *bench.menu;

    // "cl": Clamp(3302) > Constant Clamp(552) — 가장 높은 점수를 고른다.
    REQUIRE(bench.Search("cl"));
    CHECK(menu.Search() == "cl");
    CHECK(menu.ShownEntryCount() == 2);
    CHECK(bench.VisibleIs({2, 4}));
    CHECK(bench.SelectedIs("Clamp"));
    // 모든 검색어가 맞아야 보인다.
    REQUIRE(bench.Search("cl macro"));
    CHECK(bench.VisibleIs({2}));
    CHECK(bench.SelectedIs("Constant Clamp"));
    // 맞는 것이 없으면 빈 나무다.
    REQUIRE(bench.Search("zzz"));
    CHECK(menu.ShownEntryCount() == 0);
    CHECK(bench.Visible().IsEmpty());
    CHECK(!menu.SelectedEntry());
    // 검색을 지우면 고름이 없다.
    REQUIRE(bench.Search(""));
    CHECK(!menu.SelectedEntry());
    CHECK(menu.ShownEntryCount() == 7);
}

TEST(GraphView_ActionMenuTieSelectsFirst) {
    // 같은 점수면 정렬 순서가 앞선 것이다(분류 A가 Z보다 앞).
    const GraphActionEntry ties[] = {MenuEntry("Beta Node", "Zeta"),
                                     MenuEntry("Beta Node", "Alpha")};
    MenuBench bench(ties);
    REQUIRE(bench.ok);
    REQUIRE(bench.Search("beta"));
    const Optional<usize> selected = bench.menu->SelectedEntry();
    REQUIRE(selected);
    CHECK(*selected == 0);
    CHECK(bench.menu->EntryAt(0).category == "Alpha");
}

TEST(GraphView_ActionMenuKeys) {
    MenuBench bench(SampleEntries);
    REQUIRE(bench.ok);
    GraphActionMenu& menu = *bench.menu;
    // 초점은 검색 상자로 간다(검색 상자에서 위·아래가 올라온다).
    REQUIRE(bench.app.SetFocus(0, bench.menu));
    REQUIRE(bench.Search("cl"));
    CHECK(bench.SelectedIs("Clamp"));

    // 위·아래는 보이는 잎 사이로 옮기고 끝에서 멈춘다.
    REQUIRE(bench.Key(input::Key::Up));
    CHECK(bench.SelectedIs("Constant Clamp"));
    REQUIRE(bench.Key(input::Key::Up));
    CHECK(bench.SelectedIs("Constant Clamp"));
    REQUIRE(bench.Key(input::Key::Down));
    CHECK(bench.SelectedIs("Clamp"));
    REQUIRE(bench.Key(input::Key::Down));
    CHECK(bench.SelectedIs("Clamp"));

    // Enter는 고른 항목을 실행한다.
    REQUIRE(bench.Key(input::Key::Enter));
    CHECK(bench.chosen == 1);
    CHECK(bench.chosenName == "Clamp");

    // 고른 것이 없으면 보이는 항목이 하나일 때 그것이다.
    REQUIRE(bench.Search("multi"));
    menu.Tree()->ClearSelection();
    CHECK(!menu.SelectedEntry());
    CHECK(menu.Confirm());
    CHECK(bench.chosen == 2);
    CHECK(bench.chosenName == "Multiply");
    // 둘 이상이면 실행하지 않는다.
    REQUIRE(bench.Search("cl"));
    menu.Tree()->ClearSelection();
    CHECK(!menu.Confirm());
    CHECK(bench.chosen == 2);

    // 고른 것이 없으면 아래가 처음 보이는 잎을 고른다.
    REQUIRE(bench.Key(input::Key::Down));
    CHECK(bench.SelectedIs("Constant Clamp"));
}

TEST(GraphView_ActionMenuRowsClickAndToolTip) {
    MenuBench bench(SampleEntries);
    REQUIRE(bench.ok);
    GraphActionMenu& menu = *bench.menu;

    // 잎 tooltip은 항목 tooltip이다(비면 없음).
    const ui::Element* clamp = bench.Row("Clamp");
    const ui::Element* add = bench.Row("Add");
    REQUIRE(clamp != nullptr);
    REQUIRE(add != nullptr);
    CHECK(clamp->HasToolTip());
    CHECK(!add->HasToolTip());
    CHECK(menu.KeyToolTip(menu.ChildKey(0, 2)).IsEmpty());

    // 잎을 누르면 실행한다.
    const Optional<Vec2> addPoint = bench.RowPoint("Add");
    REQUIRE(addPoint);
    REQUIRE(bench.Click(*addPoint));
    CHECK(bench.chosen == 1);
    CHECK(bench.chosenName == "Add");

    // 분류를 누르면 펼침이 바뀐다(실행하지 않는다).
    const uint64 math = menu.ChildKey(0, 2);
    CHECK(menu.Tree()->IsExpanded(math));
    const Optional<Vec2> mathPoint = bench.RowPoint("Math");
    REQUIRE(mathPoint);
    REQUIRE(bench.Click(*mathPoint));
    CHECK(!menu.Tree()->IsExpanded(math));
    CHECK(bench.chosen == 1);
    CHECK(bench.VisibleIs({1, 2, 0}));

    // 번호로 실행한다(범위 밖은 거짓).
    CHECK(menu.ChooseEntry(0));
    CHECK(bench.chosenName == "Output");
    CHECK(!menu.ChooseEntry(42));
}

// 기본 크기는 UE와 같다: 내용 400에 둘레 5, 글자 9.
TEST(GraphView_ActionMenuMetrics) {
    MenuBench bench(SampleEntries);
    REQUIRE(bench.ok);
    const GraphActionMenu& menu = *bench.menu;
    CHECK(menu.ComputeDesiredSize(1.0f) == (Vec2{410, 410}));
    CHECK(menu.Style().rowFontSize == 9.0f);
    const ui::Geometry& search = menu.SearchField()->GetGeometry();
    const ui::Geometry& tree = menu.Tree()->GetGeometry();
    const auto above = search.WindowBounds();
    const auto below = tree.WindowBounds();
    REQUIRE(above && below);
    CHECK(below.Value().min.y - above.Value().max.y == menu.Style().searchGap);
}

TEST(GraphView_ActionMenuHighlights) {
    MenuBench bench(SampleEntries);
    REQUIRE(bench.ok);
    GraphActionMenu& menu = *bench.menu;
    REQUIRE(bench.Search("CL"));
    // 검색어는 접혀 소문자이고 이름은 ASCII 대소문자 무시로 맞춘다.
    const Optional<usize> clamp = bench.Find("Constant Clamp");
    REQUIRE(clamp);
    uint64 key = 0;
    for (uint32 index = 0; index < menu.ChildCount(menu.ChildKey(0, 0)); ++index) {
        key = menu.ChildKey(menu.ChildKey(0, 0), index);
    }

    REQUIRE(menu.KeyLabel(key) == "Constant Clamp");
    Array<ui::TextByteRange> ranges(bench.allocator);
    REQUIRE(menu.KeyHighlights(key, ranges));
    REQUIRE(ranges.Size() == 1);
    CHECK(ranges[0] == (ui::TextByteRange{9, 11}));
    // 검색어가 없으면 강조도 없다.
    REQUIRE(bench.Search(""));
    REQUIRE(menu.KeyHighlights(menu.ChildKey(0, 3), ranges));
    CHECK(ranges.IsEmpty());
}

} // namespace graph_action_menu_tests_file
