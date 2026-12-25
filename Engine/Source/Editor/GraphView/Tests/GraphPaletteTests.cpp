#include "GraphCanvasTestBench.h"
#include "GraphForwardingModel.h"

#include <Base/InitializerList.h>
#include <EditorFramework/DragDrop/EditorDragOperation.h>
#include <GraphView/GraphActionMenu.h>
#include <GraphView/GraphCommentAction.h>
#include <GraphView/GraphPalette.h>
#include <GraphView/GraphWireCurve.h>
#include <TestSupport/Test.h>
#include <UiCore/DragEvent.h>
#include <UiFramework/Colors/ColorBlock.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextLabel.h>

// 노드 팔레트 시험이다(Docs/Design/NodeGraph 11.4.13절 GD-V102–GD-V105·GD-V109a): 노드 메뉴와 같은
// 분류, 검색, 다시 넣어도 남는 것(검색어·접은 분류·고른 항목), 두 번 누르기, 줄인 이름의 툴팁, 색
// 칸과 항목 메뉴, 자리별 끌어 놓기, 호스트가 더한 메뉴 항목.

using namespace rocks;

namespace graph_palette_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::GraphCanvas;
using editor::GraphPalette;
using editor::GraphPinRef;
using editor::GraphViewTransform;
using editor::test::CanvasBench;
using editor::test::GraphForwardingModel;
using editor::test::GraphViewTestShaper;

namespace {

constexpr Vec2 PaletteViewport{300, 500};
// 긴 이름이 줄어드는 폭이다.
constexpr Vec2 PaletteNarrow{90, 500};
// 가장 짧은 이름도 줄어드는 폭이다.
constexpr Vec2 PaletteTiny{50, 500};
// 노드와 연결선이 없는 캔버스 점이다.
constexpr Vec2 PaletteEmptyPoint{704, 496};

GraphActionEntry PaletteEntry(StringView name, StringView category,
                              StringView tooltip = {}) noexcept {
    GraphActionEntry entry;
    entry.displayName = name;
    entry.category = category;
    entry.tooltip = tooltip;
    return entry;
}

GraphActionEntry TypedEntry(StringView name, Name type) noexcept {
    GraphActionEntry entry = PaletteEntry(name, "Test");
    entry.nodeType = type;
    return entry;
}

struct PaletteBench {
    PaletteBench() noexcept : app(allocator) {
        ok = Setup();
    }

    bool Setup() noexcept {
        auto shaper = SharedPtr<GraphViewTestShaper>::TryMake(allocator, allocator);
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!shaper || !overlay) {
            return false;
        }

        auto made = SharedPtr<GraphPalette>::TryMake(allocator, allocator,
                                                     SharedPtr<ui::TextShaper>(shaper.Value()));
        if (!made || !made.Value()->Initialize() || !overlay.Value()->TryAddChild(made.Value())) {
            return false;
        }

        palette = made.Value();
        root = overlay.Value();
        app.SetRoot(root);
        return Paint();
    }

    bool Paint(Vec2 size = PaletteViewport) noexcept {
        return static_cast<bool>(app.UpdatePaintCache(ui::Geometry::Root(size, {}), 1));
    }

    // 지금 보이는 label 행의 번호다.
    Optional<usize> RowOf(StringView label) const noexcept {
        ui::TreeView& tree = *palette->Tree();
        for (usize row = 0; row < tree.RowCount(); ++row) {
            if (palette->KeyLabel(tree.ItemAtRow(row).key) == label) {
                return row;
            }
        }

        return {};
    }

    uint64 KeyOf(StringView label) const noexcept {
        const Optional<usize> row = RowOf(label);
        return row ? palette->Tree()->ItemAtRow(*row).key : 0;
    }

    bool SelectedIs(StringView name) const noexcept {
        const Optional<usize> selected = palette->SelectedEntry();
        return selected && palette->EntryAt(*selected).displayName == name;
    }

    // label 행 가운데를 clicks번 이어 누른다.
    bool Click(StringView label, uint8 clicks) noexcept {
        const Optional<usize> row = RowOf(label);
        if (!row) {
            return false;
        }

        const ui::Geometry& geometry = palette->Tree()->ChildAt(*row)->GetGeometry();
        const Vec2 at = geometry.render.Apply(geometry.size * 0.5f);
        for (uint8 click = 1; click <= clicks; ++click) {
            ui::PointerEvent down{ui::PointerEventType::Down, at};
            down.clickCount = click;
            ui::PointerEvent up{ui::PointerEventType::Up, at};
            if (!app.RoutePointer(down) || !app.RoutePointer(up)) {
                return false;
            }
        }

        return Paint();
    }

    SystemAllocator allocator;
    SharedPtr<GraphPalette> palette;
    SharedPtr<ui::Overlay> root;
    ui::Application app;
    bool ok = false;
};

const GraphActionEntry PaletteEntries[] = {
    PaletteEntry("Multiply", "Math"),
    PaletteEntry("Clamp", "Math", "Limits In to at most Max."),
    PaletteEntry("Sin", "Math|Trigonometry"),
    PaletteEntry("Constant", "Constants"),
    PaletteEntry("Constant Clamp", "Macros"),
};

ui::DragEvent DropAt(Vec2 at, const SharedPtr<ui::DragOperation>& drag) noexcept {
    return {.pointer = {ui::PointerEventType::Move, at}, .modifiers = {}, .operation = drag};
}

// 캔버스와 팔레트를 따로 두고, 팔레트 항목 하나를 캔버스로 끈다.
// 다른 노드에서 떨어진 자리다.
constexpr Vec2 PaletteFarAdd{2000, 0};

struct PaletteDropBench {
    PaletteDropBench() noexcept {
        ok = palette.ok && bench.Make();
        if (ok) {
            bench.canvas->SetView(GraphViewTransform{});
            ok = bench.Paint();
        }
    }

    // entry를 끄는 연산이다.
    SharedPtr<ui::DragOperation> Drag(const GraphActionEntry& entry) noexcept {
        const GraphActionEntry entries[] = {entry};
        if (!palette.palette->SetEntries(entries)) {
            return {};
        }

        auto drag = palette.palette->MakeDrag(0);
        return drag ? drag.Value() : SharedPtr<ui::DragOperation>();
    }

    usize NodeCount() noexcept {
        auto read = bench.model->Read();
        return read ? read.Value().View().FindGraph(SampleMain)->nodes.Size() : usize{0};
    }

    usize EdgeCount() noexcept {
        auto read = bench.model->Read();
        return read ? read.Value().View().FindGraph(SampleMain)->edges.Size() : usize{0};
    }

    CanvasBench bench;
    PaletteBench palette;
    bool ok = false;
};

// element 아래(자기 포함)에 글이 text인 글자가 있는지다.
bool ShowsLabel(const ui::Element& element, StringView text) noexcept {
    if (element.IsA<ui::TextLabel>() &&
        ui::StaticElementCast<ui::TextLabel>(element).BoundText().SourcePattern() == text) {
        return true;
    }

    for (usize index = 0; index < element.ChildCount(); ++index) {
        if (ShowsLabel(*element.ChildAt(index), text)) {
            return true;
        }
    }

    return false;
}

// 끄는 동안 커서 옆에 보이는 글이다.
StringView HintOf(const SharedPtr<ui::DragOperation>& drag) noexcept {
    const auto* operation = ui::DragOperationCast<editor::EditorDragOperation>(drag.Get());
    return operation != nullptr ? operation->ShownText().SourcePattern() : StringView();
}

} // namespace

// 처음에 모두 펼치고, 검색하면 가장 맞는 항목을 고른다. 검색 상자에서 아래 키가 다음 항목으로
// 옮긴다.
TEST(GraphView_PaletteListsAndSearches) {
    PaletteBench bench;
    REQUIRE(bench.ok);
    GraphPalette& palette = *bench.palette;
    CHECK(palette.EntryCount() == 0);
    REQUIRE(palette.SetEntries(PaletteEntries));
    REQUIRE(bench.Paint());
    CHECK(palette.EntryCount() == 5 && palette.ShownEntryCount() == 5);
    for (const char* label : {"Constants", "Constant", "Macros", "Constant Clamp", "Math",
                              "Trigonometry", "Sin", "Clamp", "Multiply"}) {
        CHECK(bench.RowOf(label));
    }

    CHECK(palette.IsCategoryKey(bench.KeyOf("Math")));
    CHECK(!palette.IsCategoryKey(bench.KeyOf("Clamp")));
    CHECK(!palette.SelectedEntry());

    REQUIRE(palette.SetSearch("cl"));
    REQUIRE(bench.Paint());
    CHECK(palette.ShownEntryCount() == 2);
    CHECK(bench.SelectedIs("Clamp"));
    CHECK(!bench.RowOf("Multiply"));

    REQUIRE(bench.app.SetFocus(0, bench.palette));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Up)));
    CHECK(bench.SelectedIs("Constant Clamp"));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Down)));
    CHECK(bench.SelectedIs("Clamp"));
}

// 다시 넣어도 검색어, 접은 분류, 고른 항목은 그대로다. 검색어를 바꾸면 모두 펼친다.
TEST(GraphView_PaletteKeepsStateOnNewEntries) {
    PaletteBench bench;
    REQUIRE(bench.ok);
    GraphPalette& palette = *bench.palette;
    REQUIRE(palette.SetEntries(PaletteEntries));
    REQUIRE(bench.Paint());
    REQUIRE(palette.Tree()->SetExpanded(bench.KeyOf("Trigonometry"), false));
    REQUIRE(palette.Tree()->SetItemSelection(bench.KeyOf("Clamp"), true));
    REQUIRE(bench.Paint());

    // 앞에 새 분류가 들어와 마디 번호가 모두 밀린다.
    const GraphActionEntry more[] = {PaletteEntry("Abs", "Algebra"), PaletteEntries[0],
                                     PaletteEntries[1], PaletteEntries[2], PaletteEntries[3]};
    REQUIRE(palette.SetEntries(more));
    REQUIRE(bench.Paint());
    CHECK(bench.RowOf("Abs"));
    CHECK(!bench.RowOf("Sin"));
    CHECK(!palette.Tree()->IsExpanded(bench.KeyOf("Trigonometry")));
    CHECK(palette.Tree()->IsExpanded(bench.KeyOf("Math")));
    CHECK(bench.SelectedIs("Clamp"));

    REQUIRE(palette.SetSearch("sin"));
    REQUIRE(bench.Paint());
    CHECK(bench.RowOf("Sin") && palette.ShownEntryCount() == 1);
    REQUIRE(palette.SetEntries(PaletteEntries));
    REQUIRE(bench.Paint());
    CHECK(palette.ShownEntryCount() == 1);
    CHECK(palette.SearchField()->GetText() == "sin");

    // 고른 분류도 남고, 고른 항목이 사라지면 고름이 없다.
    REQUIRE(palette.SetSearch(""));
    REQUIRE(bench.Paint());
    REQUIRE(palette.Tree()->SetItemSelection(bench.KeyOf("Math"), true));
    REQUIRE(palette.SetEntries(more));
    REQUIRE(bench.Paint());
    CHECK(palette.Tree()->SelectedKey() == Optional<uint64>(bench.KeyOf("Math")));
    REQUIRE(palette.Tree()->SetItemSelection(bench.KeyOf("Abs"), true));
    REQUIRE(palette.SetEntries(PaletteEntries));
    REQUIRE(bench.Paint());
    CHECK(!palette.Tree()->SelectedKey());
}

// 한 번 누르면 고르기만 하고, 분류를 두 번 누르면 접고 펼친다.
TEST(GraphView_PaletteClicks) {
    PaletteBench bench;
    REQUIRE(bench.ok);
    GraphPalette& palette = *bench.palette;
    REQUIRE(palette.SetEntries(PaletteEntries));
    REQUIRE(bench.Paint());
    REQUIRE(bench.Click("Macros", 1));
    CHECK(palette.Tree()->IsExpanded(bench.KeyOf("Macros")));
    CHECK(palette.Tree()->SelectedKey() == Optional<uint64>(bench.KeyOf("Macros")));
    REQUIRE(bench.Click("Macros", 2));
    CHECK(!palette.Tree()->IsExpanded(bench.KeyOf("Macros")));
    CHECK(!bench.RowOf("Constant Clamp"));
    REQUIRE(bench.Click("Macros", 2));
    CHECK(palette.Tree()->IsExpanded(bench.KeyOf("Macros")));
    REQUIRE(bench.Click("Multiply", 2));
    CHECK(bench.SelectedIs("Multiply"));
}

// 폭이 모자라 이름을 줄이면 설명이 없는 항목도 툴팁이 생기고, 넓어지면 없어진다. 줄어든 이름의
// 툴팁은 첫 줄이 온 이름이다.
TEST(GraphView_PaletteShortenedNameToolTip) {
    PaletteBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.palette->SetEntries(PaletteEntries));
    REQUIRE(bench.Paint());
    const auto hasToolTip = [&bench](StringView label) noexcept {
        const Optional<usize> row = bench.RowOf(label);
        return row && bench.palette->Tree()->ChildAt(*row)->HasToolTip();
    };
    CHECK(!hasToolTip("Constant Clamp") && hasToolTip("Clamp"));
    REQUIRE(bench.Paint(PaletteNarrow));
    CHECK(hasToolTip("Constant Clamp") && hasToolTip("Clamp"));
    const auto shows = [&bench](StringView label, StringView text) noexcept {
        const Optional<usize> row = bench.RowOf(label);
        if (!row) {
            return false;
        }

        auto tip = bench.palette->Tree()->ChildAt(*row)->MakeToolTip();
        return tip && ShowsLabel(*tip.Value(), text);
    };
    CHECK(shows("Clamp", "Limits In to at most Max."));
    CHECK(shows("Constant Clamp", "Constant Clamp"));
    REQUIRE(bench.Paint(PaletteTiny));
    CHECK(shows("Clamp", "Clamp\nLimits In to at most Max."));
    REQUIRE(bench.Paint());
    CHECK(!hasToolTip("Constant Clamp") && hasToolTip("Clamp"));
}

// 키 글자는 행의 오른쪽 끝에 다 보이고, 이름이 줄어든다. 분류와 키가 없는 항목에는 없다. 글이
// 바뀌면 다시 묻는다.
TEST(GraphView_PaletteKeyTexts) {
    PaletteBench bench;
    REQUIRE(bench.ok);
    GraphPalette& palette = *bench.palette;
    StringView shown = "Shift+C";
    palette.SetKeyTextSource(
        editor::GraphActionKeyText::CreateLambda([&shown](const GraphActionEntry& entry) noexcept {
            return entry.displayName == "Constant Clamp" ? Text::FromValue(shown) : Text();
        }));
    REQUIRE(palette.SetEntries(PaletteEntries));
    REQUIRE(bench.Paint(PaletteNarrow));
    const auto keyLabel = [&bench](StringView label) noexcept {
        const Optional<usize> row = bench.RowOf(label);
        ui::Element* element = row ? bench.palette->Tree()->ChildAt(*row) : nullptr;
        ui::Element* last =
            element != nullptr ? element->ChildAt(element->ChildCount() - 1) : nullptr;
        return last != nullptr && last->IsA<ui::TextLabel>() &&
                       last->GetVisibility() != ui::Visibility::Collapsed
                   ? &ui::StaticElementCast<ui::TextLabel>(*last)
                   : nullptr;
    };
    const ui::TextLabel* key = keyLabel("Constant Clamp");
    REQUIRE(key != nullptr);
    CHECK(key->BoundText().SourcePattern() == "Shift+C");
    CHECK(keyLabel("Multiply") == nullptr && keyLabel("Math") == nullptr);

    const ui::Element* row = palette.Tree()->ChildAt(*bench.RowOf("Constant Clamp"));
    const ui::Geometry& keyBox = key->GetGeometry();
    const ui::Geometry& nameBox = row->ChildAt(row->ChildCount() - 2)->GetGeometry();
    const float keyLeft = keyBox.render.Apply({}).x;
    CHECK(keyBox.size.x >= key->GetDesiredSize().x);
    CHECK(nameBox.render.Apply(nameBox.size).x <= keyLeft);
    CHECK(keyBox.render.Apply(keyBox.size).x <=
          row->GetGeometry().render.Apply(row->GetGeometry().size).x);
    CHECK(palette.Tree()->ChildAt(*bench.RowOf("Constant Clamp"))->HasToolTip());

    shown = "K";
    palette.RefreshKeyTexts();
    REQUIRE(bench.Paint());
    key = keyLabel("Constant Clamp");
    REQUIRE(key != nullptr);
    CHECK(key->BoundText().SourcePattern() == "K");
    palette.SetKeyTextSource({});
    palette.RefreshKeyTexts();
    REQUIRE(bench.Paint());
    CHECK(keyLabel("Constant Clamp") == nullptr);
}

// 색을 준 항목만 이름 앞에 색 칸이 있고, 이름은 그 오른쪽에 선다(GD-V148).
TEST(GraphView_PaletteSwatches) {
    constexpr LinearColor Glow{1.0f, 0.5f, 0.0f, 1.0f};
    PaletteBench bench;
    REQUIRE(bench.ok);
    GraphPalette& palette = *bench.palette;
    palette.SetSwatchSource(
        GraphPalette::SwatchSource::CreateLambda([Glow](const GraphActionEntry& entry) noexcept {
            return entry.displayName == "Clamp" ? Optional<LinearColor>(Glow)
                                                : Optional<LinearColor>();
        }));
    REQUIRE(palette.SetEntries(PaletteEntries));
    REQUIRE(bench.Paint());
    const auto swatchOf = [&bench](StringView label) noexcept -> const ui::ColorBlock* {
        const Optional<usize> row = bench.RowOf(label);
        const ui::Element* element = row ? bench.palette->Tree()->ChildAt(*row) : nullptr;
        for (usize index = 0; element != nullptr && index < element->ChildCount(); ++index) {
            const auto* block = ui::ElementCast<ui::ColorBlock>(element->ChildAt(index));
            if (block != nullptr && block->GetVisibility() != ui::Visibility::Collapsed) {
                return block;
            }
        }

        return nullptr;
    };
    const auto nameLeft = [&bench](StringView label) noexcept {
        const ui::Element* row = bench.palette->Tree()->ChildAt(*bench.RowOf(label));
        return row->ChildAt(row->ChildCount() - 2)->GetGeometry().render.Apply({}).x;
    };
    const ui::ColorBlock* swatch = swatchOf("Clamp");
    REQUIRE(swatch != nullptr);
    CHECK(swatch->GetColor() == Glow);
    CHECK(swatchOf("Multiply") == nullptr && swatchOf("Math") == nullptr);
    const ui::Geometry& box = swatch->GetGeometry();
    CHECK(box.render.Apply(box.size).x < nameLeft("Clamp"));
    CHECK(nameLeft("Clamp") > nameLeft("Multiply"));
}

// 항목을 두 번 누르거나 오른쪽 버튼으로 누르면 호스트에 알린다. 분류와 빈 곳에는 메뉴가 없다.
TEST(GraphView_PaletteEntryActions) {
    PaletteBench bench;
    REQUIRE(bench.ok);
    GraphPalette& palette = *bench.palette;
    REQUIRE(palette.SetEntries(PaletteEntries));
    REQUIRE(bench.Paint());
    struct Seen {
        String activated;
        String extended;
        usize activations = 0;
        usize menus = 0;
    };

    Seen seen{.activated = String(bench.allocator), .extended = String(bench.allocator)};
    CHECK(!palette.OpenEntryMenu(0, {20, 60}));
    // 메뉴 자리는 Tab으로 가지 않는다.
    CHECK(!palette.EntryMenu()->SupportsKeyboardFocus());
    palette.SetOnEntryActivated(
        GraphPalette::EntryHandler::CreateLambda([&seen](const GraphActionEntry& entry) noexcept {
            ++seen.activations;
            CHECK(seen.activated.TryAssign(entry.displayName));
        }));
    palette.SetOnExtendEntryMenu(GraphPalette::EntryMenuHandler::CreateLambda(
        [&seen](const GraphActionEntry& entry, ui::MenuBuilder& menu) noexcept {
            ++seen.menus;
            CHECK(seen.extended.TryAssign(entry.displayName));
            menu.AddEntry(Text(Invariant("Show")),
                          {.execute = Delegate<void()>::CreateLambda([]() noexcept {})});
        }));
    REQUIRE(bench.Click("Multiply", 2));
    CHECK(seen.activations == 1 && seen.activated.View() == "Multiply");
    REQUIRE(bench.Click("Macros", 2));
    CHECK(seen.activations == 1);
    REQUIRE(bench.Click("Macros", 2));

    const auto rightClick = [&bench](StringView label) noexcept {
        const ui::Geometry& row =
            bench.palette->Tree()->ChildAt(*bench.RowOf(label))->GetGeometry();
        const Vec2 at = row.render.Apply(row.size * 0.5f);
        ui::PointerEvent down{ui::PointerEventType::Down, at};
        down.button = input::MouseButton::Right;
        ui::PointerEvent up{ui::PointerEventType::Up, at};
        up.button = input::MouseButton::Right;
        (void)bench.app.RoutePointer(down);
        (void)bench.app.RoutePointer(up);
        return bench.Paint();
    };
    REQUIRE(rightClick("Math"));
    CHECK(seen.menus == 0 && !palette.EntryMenu()->IsOpen());
    REQUIRE(rightClick("Clamp"));
    CHECK(seen.menus == 1 && seen.extended.View() == "Clamp" && palette.EntryMenu()->IsOpen());
    CHECK(bench.SelectedIs("Clamp"));
    palette.EntryMenu()->Close();
}

// 빈 목록의 글은 항목이 하나도 없을 때만 보인다. 검색에 맞는 것이 없을 때는 보이지 않는다.
TEST(GraphView_PaletteEmptyText) {
    PaletteBench bench;
    REQUIRE(bench.ok);
    GraphPalette& palette = *bench.palette;
    const auto isShown = [&palette]() noexcept {
        for (usize index = 0; index < palette.ChildCount(); ++index) {
            const ui::Element* child = palette.ChildAt(index);
            if (child->IsA<ui::TextLabel>() &&
                child->GetVisibility() != ui::Visibility::Collapsed) {
                return true;
            }
        }

        return false;
    };
    REQUIRE(palette.SetEntries({}));
    CHECK(!isShown());
    REQUIRE(palette.SetEmptyText(Text(Invariant("Nothing here."))));
    REQUIRE(bench.Paint());
    CHECK(isShown());
    REQUIRE(palette.SetEntries(PaletteEntries));
    CHECK(!isShown());
    REQUIRE(palette.SetSearch("zzz"));
    CHECK(palette.ShownEntryCount() == 0 && !isShown());
    REQUIRE(palette.SetEntries({}) && palette.SetEmptyText({}));
    CHECK(!isShown());
}

// 빈 곳에 놓으면 그 자리에 노드가 하나 생기고 골라지며 undo 하나로 돌아간다. 끄는 중에 팔레트의
// 항목이 바뀌어도 된다.
TEST(GraphView_PaletteDropOnEmpty) {
    PaletteDropBench drop;
    REQUIRE(drop.ok);
    GraphCanvas& canvas = *drop.bench.canvas;
    const auto drag = drop.Drag(TypedEntry("Add", drop.bench.env.typeAdd));
    REQUIRE(drag);
    REQUIRE(drop.palette.palette->SetEntries({}));
    CHECK(HintOf(drag) == "Add");

    const usize before = drop.NodeCount();
    CHECK(canvas.OnDragOver(DropAt(PaletteEmptyPoint, drag)) == ui::DragOverReply::Accept);
    CHECK(HintOf(drag) == "Add");
    REQUIRE(canvas.OnDrop(DropAt(PaletteEmptyPoint, drag)));
    REQUIRE(drop.bench.Paint());
    CHECK(drop.NodeCount() == before + 1);
    REQUIRE(canvas.Selection().Count() == 1);
    const Optional<Box2<float>> bounds = canvas.NodeBounds(*canvas.Selection().begin());
    REQUIRE(bounds);
    CHECK(bounds->min == PaletteEmptyPoint);
    CHECK(canvas.UndoEdit() && drop.NodeCount() == before);
}

// 핀 위에 놓으면 만들고 잇는다. 이을 수 없는 종류와 노드 몸통은 거절한다.
TEST(GraphView_PaletteDropOnPin) {
    PaletteDropBench drop;
    REQUIRE(drop.ok);
    GraphCanvas& canvas = *drop.bench.canvas;
    const TestEnv& env = drop.bench.env;
    REQUIRE(canvas.JumpToNode(SampleAdd));
    REQUIRE(drop.bench.Paint());
    const Optional<Vec2> end =
        canvas.PinEndpoint(GraphPinRef{SampleAdd, env.pinResult, PinDirection::Output});
    REQUIRE(end);

    const auto flow = drop.Drag(TypedEntry("Sequence", env.typeSequence));
    REQUIRE(flow);
    CHECK(canvas.OnDragOver(DropAt(*end, flow)) == ui::DragOverReply::Reject);
    CHECK(HintOf(flow) == "{Name} cannot be connected to this pin");
    const usize nodes = drop.NodeCount();
    const usize edges = drop.EdgeCount();
    CHECK(!canvas.OnDrop(DropAt(*end, flow)) && drop.NodeCount() == nodes);

    const auto add = drop.Drag(TypedEntry("Add", env.typeAdd));
    REQUIRE(add);
    CHECK(canvas.OnDragOver(DropAt(*end, add)) == ui::DragOverReply::Accept);
    CHECK(canvas.HoveredPin());

    // 노드 몸통에서는 이유 글 없이 거절하고, 핀으로 돌아오면 다시 받는다.
    const Optional<Box2<float>> bounds = canvas.NodeBounds(SampleAdd);
    REQUIRE(bounds);
    const Vec2 title = canvas.View().GraphToPanel(bounds->min + Vec2{12, 8});
    REQUIRE(canvas.HitTestGraph(title).kind == editor::GraphHitKind::Node);
    CHECK(canvas.OnDragOver(DropAt(title, add)) == ui::DragOverReply::Reject);
    CHECK(!canvas.HoveredPin() && HintOf(add) == "Add");
    CHECK(!canvas.OnDrop(DropAt(title, add)));
    CHECK(canvas.OnDragOver(DropAt(*end, add)) == ui::DragOverReply::Accept);
    REQUIRE(canvas.OnDrop(DropAt(*end, add)));
    CHECK(drop.NodeCount() == nodes + 1 && drop.EdgeCount() == edges + 1);
    CHECK(canvas.UndoEdit() && drop.NodeCount() == nodes && drop.EdgeCount() == edges);
}

// 문서에 하나만 둘 수 있는 종류는 두 번째를 거절한다. 읽기 전용 그래프는 모두 거절한다. 호스트의
// 끌어 놓기 처리기에는 묻지 않는다.
TEST(GraphView_PaletteDropRejects) {
    PaletteDropBench drop;
    REQUIRE(drop.ok);
    GraphCanvas& canvas = *drop.bench.canvas;
    TestEnv& env = drop.bench.env;
    NodeTypeDescriptor single;
    single.type = env.Intern("Test.PaletteSingle");
    single.menu.displayName = "Single";
    single.capabilities = DefaultNodeCapabilities | NodeCapabilities::SinglePerDocument;
    REQUIRE(env.registry.RegisterNodeType(env.domain, single, ModuleLease()));
    REQUIRE(drop.bench.Paint());

    uint32 asked = 0;
    canvas.SetDropHandler(
        {.over = Delegate<ui::DragOverReply(const editor::GraphDropSpot&, const ui::DragEvent&)>::
             CreateLambda([&asked](const editor::GraphDropSpot&, const ui::DragEvent&) noexcept {
                 ++asked;
                 return ui::DragOverReply::Accept;
             })});
    const auto drag = drop.Drag(TypedEntry("Single", single.type));
    REQUIRE(drag);
    REQUIRE(canvas.OnDrop(DropAt(PaletteEmptyPoint, drag)));
    REQUIRE(drop.bench.Paint());
    const Vec2 other = PaletteEmptyPoint - Vec2{0, 200};
    CHECK(canvas.OnDragOver(DropAt(other, drag)) == ui::DragOverReply::Reject);
    CHECK(HintOf(drag) == "Only one {Name} node is allowed");
    CHECK(!canvas.OnDrop(DropAt(other, drag)));

    // 캔버스를 벗어나면 이유 글이 없어진다.
    canvas.OnDragLeave(DropAt(other, drag));
    CHECK(HintOf(drag) == "Single");

    auto wrapped =
        SharedPtr<GraphForwardingModel>::TryMake(env.allocator, env.allocator, drop.bench.model);
    REQUIRE(wrapped && wrapped.Value()->Listen());
    REQUIRE(canvas.SetModel(SharedPtr<editor::GraphViewModel>(wrapped.Value())));
    REQUIRE(drop.bench.Paint());
    wrapped.Value()->readOnly = true;
    const auto add = drop.Drag(TypedEntry("Add", env.typeAdd));
    REQUIRE(add);
    CHECK(canvas.OnDragOver(DropAt(PaletteEmptyPoint, add)) == ui::DragOverReply::Reject);
    CHECK(HintOf(add) == "This graph is read-only");
    CHECK(!canvas.OnDrop(DropAt(PaletteEmptyPoint, add)));
    CHECK(asked == 0);
    REQUIRE(canvas.SetModel({}));
    CHECK(canvas.OnDragOver(DropAt(PaletteEmptyPoint, add)) == ui::DragOverReply::Unhandled);
}

// 주석 항목은 그 자리에 주석 상자를 만든다.
TEST(GraphView_PaletteDropComment) {
    PaletteDropBench drop;
    REQUIRE(drop.ok);
    GraphActionEntry comment = PaletteEntry("New Comment", "");
    comment.kind = GraphActionKind::Comment;
    const auto drag = drop.Drag(comment);
    REQUIRE(drag);
    GraphCanvas& canvas = *drop.bench.canvas;
    REQUIRE(canvas.SelectedComments().Count() == 0);
    CHECK(canvas.OnDragOver(DropAt(PaletteEmptyPoint, drag)) == ui::DragOverReply::Accept);
    REQUIRE(canvas.OnDrop(DropAt(PaletteEmptyPoint, drag)));
    CHECK(canvas.SelectedComments().Count() == 1);
}

// 고른 노드가 있으면 새 주석이 그것을 감싸고, 이름 칸이 열리며, undo 하나로 사라진다.
TEST(GraphView_PaletteDropCommentWrapsSelection) {
    PaletteDropBench drop;
    REQUIRE(drop.ok);
    GraphCanvas& canvas = *drop.bench.canvas;
    const Guid chosen[] = {SampleAdd};
    canvas.SetSelection(chosen);
    const Optional<Box2<float>> wrapped = canvas.NodeBounds(SampleAdd);
    REQUIRE(wrapped);
    const auto drag = drop.Drag(editor::MakeCommentAction(false));
    REQUIRE(drag);
    REQUIRE(canvas.OnDrop(DropAt(PaletteEmptyPoint, drag)));
    REQUIRE(drop.bench.Paint());
    REQUIRE(canvas.SelectedComments().Count() == 1);
    const Guid made = *canvas.SelectedComments().begin();
    CHECK(canvas.RenamingComment() == made && canvas.CommentRenameBox() != nullptr);
    CHECK(canvas.CommentRenameBox()->Editor().IsFocused());
    const Optional<Box2<float>> title = canvas.CommentTitleBounds(made);
    REQUIRE(title);
    CHECK(title->min.x < wrapped->min.x && title->max.x > wrapped->max.x &&
          title->min.y < wrapped->min.y);
    CHECK(canvas.UndoEdit());
    REQUIRE(drop.bench.Paint());
    CHECK(!canvas.CommentTitleBounds(made) && !drop.bench.model->CanUndo());
}

// 연결선 위에 놓아도 그 자리에 노드만 생긴다(연결은 그대로다). 놓은 뒤 캔버스가 초점을 가진다.
TEST(GraphView_PaletteDropOnWire) {
    PaletteDropBench drop;
    REQUIRE(drop.ok);
    GraphCanvas& canvas = *drop.bench.canvas;
    const TestEnv& env = drop.bench.env;
    // 노드들이 겹쳐 있는 표본이라 Add를 멀리 옮겨 연결선을 드러낸다.
    GraphCommandList apart(drop.bench.env.allocator);
    REQUIRE(
        apart.SetLayout(SampleMain, SampleAdd,
                        MakeLayout(drop.bench.env, SampleAdd, PaletteFarAdd.x, PaletteFarAdd.y)));
    REQUIRE(drop.bench.model->Execute(apart, Text::FromValue("Move")).IsSuccess());
    REQUIRE(drop.bench.Paint());
    REQUIRE(canvas.JumpToNode(SampleAdd));
    REQUIRE(drop.bench.Paint());
    const Optional<Vec2> start =
        canvas.PinEndpoint(GraphPinRef{SampleParamA, env.pinValue, PinDirection::Output});
    const Optional<Vec2> end =
        canvas.PinEndpoint(GraphPinRef{SampleAdd, env.pinA, PinDirection::Input});
    REQUIRE(start && end);
    // 노드에 가리지 않은 연결선 위의 점이다.
    constexpr int32 Samples = 32;
    Optional<Vec2> onWire;
    for (int32 step = 1; step < Samples && !onWire; ++step) {
        const Vec2 at = editor::EvaluateWireCurve(editor::ComputeWireCurve(*start, *end),
                                                  static_cast<float>(step) / Samples);
        if (canvas.HitTestGraph(at).kind == editor::GraphHitKind::Wire) {
            onWire = at;
        }
    }

    REQUIRE(onWire);
    const auto drag = drop.Drag(TypedEntry("Add", env.typeAdd));
    REQUIRE(drag);
    const usize nodes = drop.NodeCount();
    const usize edges = drop.EdgeCount();
    CHECK(canvas.OnDragOver(DropAt(*onWire, drag)) == ui::DragOverReply::Accept);
    REQUIRE(canvas.OnDrop(DropAt(*onWire, drag)));
    CHECK(drop.NodeCount() == nodes + 1 && drop.EdgeCount() == edges);
    CHECK(drop.bench.app.GetFocus(0).Get() == &canvas);
}

// 호스트가 더한 항목은 노드 메뉴에 나오고, 고르면 그 hostItem으로 첫 값을 채운다. 끈 핀을 함께
// 넘긴다. 호스트 메뉴에는 더하지 않는다.
TEST(GraphView_CanvasMenuEntrySource) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    struct Host {
        Name type;
        Guid item = Id(0x51);
        Guid prepared{};
        usize pins = 0;
        uint32 asked = 0;
    } host;
    host.type = bench.env.typeParam;
    // 호스트는 속성이 있는 종류만 채운다.
    Array<uint8> first(bench.env.allocator);
    REQUIRE(FillRecord(first, TestParamStruct, TestParamVersion, 7));
    bench.env.schema.newNodeStruct = TestParamStruct;
    bench.env.schema.newNodeProperties = first.View();
    canvas.SetMenuEntrySource(GraphCanvas::MenuEntrySource::CreateLambda(
        [&host](const GraphMenuQuery& query, Array<GraphActionEntry>& entries) noexcept {
            ++host.asked;
            host.pins = query.fromPins.Size();
            GraphActionEntry entry = TypedEntry("Host Item", host.type);
            entry.hostItem = host.item;
            return entries.TryPushBack(entry);
        }));
    canvas.SetNodePrepare(GraphNodePrepare::CreateLambda(
        [&host](const GraphNodePrepareArgs& args, Array<uint8>&) noexcept {
            host.prepared = args.hostItem;
            return Result<void>::Success();
        }));
    const auto choose = [&canvas](StringView name) noexcept {
        editor::GraphActionMenu* menu = canvas.OpenedActionMenu();
        for (usize at = 0; menu != nullptr && at < menu->EntryCount(); ++at) {
            if (menu->EntryAt(at).displayName == name) {
                return menu->ChooseEntry(at);
            }
        }

        return false;
    };
    REQUIRE(canvas.OpenActionMenu({640, 480}, {}));
    CHECK(host.asked == 1 && host.pins == 0);
    CHECK(choose("Host Item"));
    CHECK(host.prepared == host.item && canvas.Selection().Count() == 1);

    const GraphPinRef pins[] = {{SampleAdd, bench.env.pinA, PinDirection::Input}};
    REQUIRE(canvas.OpenActionMenu({640, 480}, pins));
    CHECK(host.asked == 2 && host.pins == 1);
    canvas.CloseActionMenu();
    REQUIRE(
        canvas.OpenNodeTypeMenu({0, 0}, {.accepts = {},
                                         .chosen = Delegate<void(Name, Guid, Vec2)>::CreateLambda(
                                             [](Name, Guid, Vec2) noexcept {})}));
    CHECK(host.asked == 2);
    canvas.CloseActionMenu();

    canvas.SetMenuEntrySource(GraphCanvas::MenuEntrySource::CreateLambda(
        [](const GraphMenuQuery&, Array<GraphActionEntry>&) noexcept {
            return Result<void>::Failure(ErrorCode::Busy);
        }));
    CHECK(canvas.OpenActionMenu({0, 0}, {}).Error() == ErrorCode::Busy);
    CHECK(!canvas.ActionMenuOpen());
}

} // namespace graph_palette_tests_file
