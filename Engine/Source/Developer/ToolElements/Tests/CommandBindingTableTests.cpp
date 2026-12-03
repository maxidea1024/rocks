#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/CommandBindingTable.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Tests/BasicsBench.h>

// 단축키 칸·표 시험이다(Docs/Design/UiToolkit 34.6·34.7절 — UE SChordEditBox·단축키 편집기): 누르는
// 동안 보조 키 표시와 즉시 확정, Escape 지정, 지우기 버튼, 충돌 팝업(Override는 다른 명령의 그 칸만
// 비움, 닫힘은 바꾸지 않음), 표 검색 토큰·범주 접기·되돌리기·Reset All.

namespace rocks::ui {

namespace {

constexpr float ChordTestFontSize = 10.0f;
constexpr Vec2 ChordTestView{1200, 600};
constexpr Guid SaveCommand{0x4342, 1};
constexpr Guid OpenCommand{0x4342, 2};
constexpr Guid FindCommand{0x4342, 3};

struct ChordBench {
    explicit ChordBench(Allocator& allocator) noexcept
        : set(allocator), bindings(allocator), app(allocator) {
    }

    bool Make(Allocator& allocator, const SharedPtr<Element>& content) noexcept {
        const KeyChord ctrlS{.key = input::Key::S, .control = true};
        const KeyChord ctrlO{.key = input::Key::O, .control = true};
        if (!set.Add(SaveCommand, "Save", "Save the level", {ctrlS, {.key = input::Key::F2}},
                     "Level", "File") ||
            !set.Add(OpenCommand, "Open", "Open a level", {ctrlO, {}}, "Level", "File") ||
            !set.Add(FindCommand, "Find", "Find anything", {}, "Editor") ||
            !bindings.Register(set)) {
            return false;
        }

        app.SetClock(clock.Function());
        auto host = SharedPtr<Overlay>::TryMake(allocator, allocator);
        if (!host || !host.Value()->TryAddChild(content)) {
            return false;
        }

        app.SetRoot(host.Value());
        return Frame();
    }

    bool Frame() noexcept {
        clock.Advance(0);
        app.BeginFrame();
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root(ChordTestView, {}), 1));
    }

    bool Click(const Element& element) noexcept {
        const Vec2 at = element.GetGeometry().render.Apply(element.GetGeometry().size * 0.5f);
        return app.RoutePointer({PointerEventType::Down, at}).IsOk() &&
               app.RoutePointer({PointerEventType::Up, at}).IsOk();
    }

    void Press(input::Key key) noexcept {
        (void)app.RouteKey(0, input::InputEvent::KeyDown(key));
    }

    void Release(input::Key key) noexcept {
        (void)app.RouteKey(0, input::InputEvent::KeyUp(key));
    }

    CommandChords Chords(Guid id) const noexcept {
        return bindings.Chords(*set.Find(id));
    }

    ManualClock clock;
    CommandSet set;
    BindingManager bindings;
    Application app;
};

} // namespace

TEST(ToolElements_ChordEditBoxCapturesShowsHeldKeysAndClears) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto chord = SharedPtr<ChordEditBox>::TryMake(allocator, allocator, shaper);
    REQUIRE(shaper && chord);
    ChordBench bench(allocator);
    REQUIRE(chord.Value()->Initialize(ChordTestFontSize));
    REQUIRE(bench.Make(allocator, chord.Value()));
    REQUIRE(chord.Value()->Bind(bench.bindings, bench.set, FindCommand, CommandPrimarySlot));
    REQUIRE(bench.Frame());
    CHECK(chord.Value()->DefaultAccessibleText() == ChordUnboundText);
    CHECK(chord.Value()->ClearButton()->GetVisibility() == Visibility::Hidden);

    // 누르면 편집, 보조 키는 누르는 동안 보이고 일반 키에서 즉시 확정한다(충돌 없음).
    REQUIRE(bench.Click(*chord.Value()));
    REQUIRE(chord.Value()->IsEditing());
    bench.Press(input::Key::LeftControl);
    CHECK(chord.Value()->DefaultAccessibleText() == "Ctrl+");
    bench.Press(input::Key::K);
    bench.Release(input::Key::LeftControl);
    CHECK(!chord.Value()->IsEditing());
    CHECK((bench.Chords(FindCommand).primary == KeyChord{.key = input::Key::K, .control = true}));
    CHECK(chord.Value()->DefaultAccessibleText() == "Ctrl+K");
    REQUIRE(bench.Frame());
    CHECK(chord.Value()->ClearButton()->GetVisibility() == Visibility::Visible);

    // Escape도 단축키로 받는다(UE와 같다).
    REQUIRE(bench.Click(*chord.Value()));
    bench.Press(input::Key::Escape);
    CHECK((bench.Chords(FindCommand).primary == KeyChord{.key = input::Key::Escape}));

    // 지우기 버튼은 칸을 비운다.
    REQUIRE(bench.Frame());
    REQUIRE(bench.Click(*chord.Value()->ClearButton()));
    CHECK(bench.Chords(FindCommand).primary == KeyChord{});
    bench.app.Shutdown();
}

TEST(ToolElements_ChordEditBoxConflictOverridesOnlyTheMatchingSlot) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto chord = SharedPtr<ChordEditBox>::TryMake(allocator, allocator, shaper);
    REQUIRE(shaper && chord);
    ChordBench bench(allocator);
    REQUIRE(chord.Value()->Initialize(ChordTestFontSize));
    REQUIRE(bench.Make(allocator, chord.Value()));
    REQUIRE(chord.Value()->Bind(bench.bindings, bench.set, OpenCommand, CommandPrimarySlot));
    REQUIRE(bench.Frame());
    const KeyChord ctrlO{.key = input::Key::O, .control = true};
    const KeyChord ctrlS{.key = input::Key::S, .control = true};

    // 충돌이면 확정하지 않고 팝업을 연다. 팝업이 그냥 닫히면 바뀌지 않는다.
    REQUIRE(bench.Click(*chord.Value()));
    bench.Press(input::Key::LeftControl);
    bench.Press(input::Key::S);
    bench.Release(input::Key::LeftControl);
    REQUIRE(bench.Frame());
    CHECK(chord.Value()->IsOpen() && chord.Value()->PendingChord());
    CHECK(bench.Chords(OpenCommand).primary == ctrlO);
    chord.Value()->Close();
    REQUIRE(bench.Frame());
    CHECK(!chord.Value()->IsEditing() && bench.Chords(OpenCommand).primary == ctrlO);
    CHECK(bench.Chords(SaveCommand).primary == ctrlS);

    // Override: Save의 주 칸만 비우고(보조 F2는 그대로) Open에 지정한다.
    REQUIRE(bench.Click(*chord.Value()));
    bench.Press(input::Key::LeftControl);
    bench.Press(input::Key::S);
    bench.Release(input::Key::LeftControl);
    REQUIRE(bench.Frame());
    REQUIRE(chord.Value()->IsOpen());
    REQUIRE(chord.Value()->ConfirmOverride());
    CHECK(bench.Chords(OpenCommand).primary == ctrlS);
    CHECK(bench.Chords(SaveCommand).primary == KeyChord{});
    CHECK((bench.Chords(SaveCommand).secondary == KeyChord{.key = input::Key::F2}));
    CHECK(!chord.Value()->IsEditing());
    bench.app.Shutdown();
}

TEST(ToolElements_CommandBindingTableFiltersCollapsesAndResets) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto table = SharedPtr<CommandBindingTable>::TryMake(allocator, allocator, shaper, Platform{});
    REQUIRE(shaper && table);
    ChordBench bench(allocator);
    const CommandSet* sets[] = {&bench.set};
    REQUIRE(bench.Make(allocator, table.Value()));
    REQUIRE(table.Value()->Initialize(ChordTestFontSize, bench.bindings, sets));
    REQUIRE(bench.Frame());
    CommandBindingTable& view = *table.Value();
    CHECK(view.VisibleRows().Size() == 3);
    CHECK(view.GetAccessibleRole() == AccessibleRole::List);

    // 낱말(이름·설명), keybind:"…" 정확 일치, unbound, context:.
    REQUIRE(view.SetSearchText("level"));
    CHECK(view.VisibleRows().Size() == 2);
    REQUIRE(view.SetSearchText("keybind:\"Ctrl+S\""));
    REQUIRE(view.VisibleRows().Size() == 1);
    CHECK(view.VisibleRows()[0].command == SaveCommand);
    REQUIRE(view.SetSearchText("unbound"));
    REQUIRE(view.VisibleRows().Size() == 1);
    CHECK(view.VisibleRows()[0].command == FindCommand);
    REQUIRE(view.SetSearchText("context:Editor"));
    CHECK(view.VisibleRows().Size() == 1);
    REQUIRE(view.SetSearchText({}));

    // 범주 접기는 다음 프레임에 반영된다(누른 머리 행을 그 콜백에서 지우지 않는다).
    REQUIRE(view.SetCategoryExpanded("Level", false));
    REQUIRE(bench.Frame());
    CHECK(view.VisibleRows().Size() == 1);
    REQUIRE(view.SetCategoryExpanded("Level", true));
    REQUIRE(bench.Frame());
    REQUIRE(view.VisibleRows().Size() == 3);

    // 바인딩이 바뀌면 되돌리기가 보이고, 누르면 기본값이다. Reset All은 모두 지운다.
    REQUIRE(bench.bindings.SetChord(*bench.set.Find(FindCommand), CommandPrimarySlot,
                                    {.key = input::Key::F9}));
    const CommandBindingTable::CommandRow* find = view.FindRow(FindCommand);
    REQUIRE(find && find->reset->Differs());
    CHECK(find->primary->DefaultAccessibleText() == "F9");
    REQUIRE(bench.Frame());
    REQUIRE(bench.Click(*find->reset));
    CHECK(bench.Chords(FindCommand).primary == KeyChord{} && !find->reset->Differs());
    REQUIRE(bench.bindings.SetChord(*bench.set.Find(SaveCommand), CommandPrimarySlot, {}));
    view.ResetAll();
    CHECK(!bench.bindings.DiffersFromDefault(*bench.set.Find(SaveCommand)));
    bench.app.Shutdown();
}

} // namespace rocks::ui
