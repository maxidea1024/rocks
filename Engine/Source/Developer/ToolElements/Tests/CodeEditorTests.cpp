#include "CodeViewTestBench.h"

#include <ToolElements/Code/CodeEditor.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Private/Code/CodeFindBar.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Scrolling/ScrollBar.h>

// 찾기 칸과 스크롤 막대가 붙은 코드 편집기의 시험이다(Docs/Design/UiToolkit 53.13.6절의 표).

namespace rocks::ui {

namespace code_editor_tests_file {

using namespace code_tests;
using input::Key;

struct CodeEditorBench : CodeViewBench {
    SharedPtr<CodeEditor> editor;

    bool Start(StringView text, CodeView::Args args = {}) noexcept {
        auto madeShaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
        auto host = SharedPtr<Overlay>::TryMake(allocator, allocator);
        if (!madeShaper || !host) {
            return false;
        }

        shaper = madeShaper.Value();
        args.fontSize = CodeTestFontSize;
        auto made =
            SharedPtr<CodeEditor>::TryMake(allocator, allocator, shaper,
                                           Platform{.readClipboardText = &ReadCodeTestClipboard,
                                                    .writeClipboardText = &WriteCodeTestClipboard});
        if (!made || !made.Value()->Initialize(args) || !made.Value()->View().SetText(text) ||
            !host.Value()->TryAddChild(made.Value())) {
            return false;
        }

        editor = made.Value();
        view = SharedPtr<CodeView>(editor->FindChild(&editor->View()), &editor->View());
        view->SetOnTextChanged(Delegate<void()>::CreateLambda([this]() noexcept { ++changes; }));
        app.SetRoot(host.Value());
        return Paint() && Focus();
    }

    CodeFindBar& Find() const noexcept {
        return editor->FindBar();
    }

    // "current / total"이 맞는지다.
    bool Shows(usize current, usize total) const noexcept {
        const auto index = view->Search().IndexOf(view->Selection().Range());
        return view->Search().Count() == total && (index ? *index + 1 : 0) == current;
    }

    bool FindIsFocused() const noexcept {
        return Find().Search().Box()->Editor().IsFocused();
    }
};

TEST(ToolElements_CodeEditorFindsAsTyped) {
    CodeEditorBench bench;
    REQUIRE(bench.Start("rock\nroll rock\nrow"));
    bench.SetCaret(1, 0);
    CHECK(bench.Control(Key::F));
    CHECK(bench.editor->FindMode() == CodeFindMode::Find && bench.FindIsFocused());
    CHECK(bench.Shows(0, 0));

    // 선택 처음부터 찾으므로 글자를 더해도 같은 자리에서 넓어진다.
    CHECK(bench.TypeText("ro") && bench.SelectionIs({1, 0}, {1, 2}) && bench.Shows(2, 4));
    CHECK(bench.TypeText("c") && bench.SelectionIs({1, 5}, {1, 8}) && bench.Shows(2, 2));
    // 다음·이전은 끝에서 돈다. 초점은 찾기 칸에 남는다.
    CHECK(bench.Tap(Key::Enter) && bench.SelectionIs({0, 0}, {0, 3}) && bench.Shows(1, 2));
    CHECK(bench.Shift(Key::Enter) && bench.SelectionIs({1, 5}, {1, 8}));
    CHECK(bench.Tap(Key::F3) && bench.SelectionIs({0, 0}, {0, 3}));
    CHECK(bench.Shift(Key::F3) && bench.SelectionIs({1, 5}, {1, 8}));
    CHECK(bench.FindIsFocused());
    // 없는 글이면 선택은 그대로다.
    CHECK(bench.TypeText("x") && bench.Shows(0, 0) && bench.SelectionIs({1, 5}, {1, 8}));

    CHECK(bench.Tap(Key::Escape));
    CHECK(bench.editor->FindMode() == CodeFindMode::Closed && bench.view->IsFocused());
    CHECK(bench.SelectionIs({1, 5}, {1, 8}) && bench.changes == 0);
}

TEST(ToolElements_CodeEditorFindText) {
    CodeEditorBench bench;
    REQUIRE(bench.Start("one two\ntwo one"));
    const SearchBox& box = bench.Find().Search();
    // 한 줄 선택을 채우고, 여러 줄 선택이나 빈 선택이면 마지막 글을 쓴다.
    bench.view->Select({{0, 4}, {0, 7}});
    CHECK(bench.Control(Key::F) && box.GetText() == "two" && bench.Shows(1, 2));
    CHECK(bench.Tap(Key::Escape));
    bench.view->Select({{0, 1}, {1, 1}});
    CHECK(bench.Control(Key::F) && box.GetText() == "two" && bench.Shows(0, 2));
    // 전체가 골라져 있어 바로 고쳐 쓴다.
    CHECK(bench.TypeText("one") && box.GetText() == "one");

    // 닫힌 뒤에도 F3은 마지막 글로 움직인다.
    CHECK(bench.Tap(Key::Escape));
    bench.SetCaret(0, 3);
    CHECK(bench.Tap(Key::F3) && bench.SelectionIs({1, 4}, {1, 7}));
    CHECK(bench.editor->FindMode() == CodeFindMode::Closed);

    // 고른 글이나 caret의 단어를 바로 찾는다.
    bench.SetCaret(0, 5);
    CHECK(bench.Control(Key::F3) && bench.SelectionIs({1, 0}, {1, 3}));
    bench.view->Select({{0, 0}, {0, 2}});
    CHECK(bench.Control(Key::F3) && bench.SelectionIs({1, 4}, {1, 6}));
}

TEST(ToolElements_CodeEditorFindOptions) {
    CodeEditorBench bench;
    REQUIRE(bench.Start("Rock rocks rock"));
    bench.view->Select({{0, 11}, {0, 15}});
    REQUIRE(bench.Control(Key::F) && bench.Shows(3, 3));
    const Key alt[] = {Key::LeftAlt};
    CHECK(bench.Tap(Key::C, alt) && bench.Shows(2, 2));
    CHECK(bench.Find().MatchCase().GetState() == CheckState::Checked);
    CHECK(bench.Tap(Key::W, alt) && bench.Shows(1, 1));
    CHECK(bench.Tap(Key::C, alt) && bench.Shows(2, 2));
    CHECK(bench.Find().MatchCase().GetState() == CheckState::Unchecked);

    // 단추로도 바꾼다.
    const Geometry& geometry = bench.Find().WholeWord().GetGeometry();
    const Vec2 center = geometry.render.Apply(geometry.size * 0.5f);
    CHECK(bench.Click(center) && bench.Shows(3, 3));
}

TEST(ToolElements_CodeEditorReplaces) {
    CodeEditorBench bench;
    REQUIRE(bench.Start("aa b aa\naa"));
    REQUIRE(bench.Control(Key::H));
    CHECK(bench.editor->FindMode() == CodeFindMode::Replace && bench.FindIsFocused());
    REQUIRE(bench.TypeText("aa") && bench.Shows(1, 3));
    REQUIRE(bench.app.SetFocus(0, bench.Find().Replacement().Editor()));
    REQUIRE(bench.TypeText("aaa"));

    // 바꾼 글 안에서는 다시 찾지 않는다.
    CHECK(bench.Tap(Key::Enter) && bench.Is("aaa b aa\naa") && bench.SelectionIs({0, 6}, {0, 8}));
    CHECK(bench.view->Undo() && bench.Is("aa b aa\naa") && bench.SelectionIs({0, 0}, {0, 2}));

    // 모두 바꾸기는 되돌리기 한 칸이다. caret은 같은 글자 앞에 남는다.
    bench.SetCaret(0, 4);
    bench.changes = 0;
    ActionButton& all = bench.Find().ReplaceButton(true);
    const Vec2 center = all.GetGeometry().render.Apply(all.GetGeometry().size * 0.5f);
    CHECK(bench.Click(center) && bench.Is("aaa b aaa\naaa"));
    CHECK(bench.CaretIs(0, 5) && bench.changes == 1);
    CHECK(bench.view->Undo() && bench.Is("aa b aa\naa") && !bench.view->Document().CanUndo());
}

TEST(ToolElements_CodeEditorReadOnly) {
    CodeEditorBench bench;
    REQUIRE(bench.Start("aa aa", {.readOnly = true}));
    (void)bench.Control(Key::H);
    CHECK(bench.editor->FindMode() == CodeFindMode::Closed && bench.view->IsFocused());
    CHECK(bench.Control(Key::F) && bench.TypeText("aa") && bench.Shows(1, 2));

    // 연 뒤에 읽기 전용이 되면 바꾸지 않는다.
    bench.view->SetReadOnly(false);
    REQUIRE(bench.Control(Key::H));
    bench.view->SetReadOnly(true);
    CHECK(!bench.Find().ReplaceButton(true).IsEnabled());
    REQUIRE(bench.app.SetFocus(0, bench.Find().Replacement().Editor()));
    CHECK(bench.Tap(Key::Enter) && bench.Is("aa aa"));
}

TEST(ToolElements_CodeEditorGoesToLine) {
    CodeEditorBench bench;
    String text(bench.allocator);
    REQUIRE(MakeRows(50, text));
    REQUIRE(bench.Start(text.View()));
    EditableTextBox& box = bench.Find().LineNumber();
    bench.SetCaret(4, 2);
    CHECK(bench.Control(Key::G) && box.Editor().IsFocused() && box.Editor().GetText() == "5");
    CHECK(bench.TypeText("30") && bench.Tap(Key::Enter));
    CHECK(bench.CaretIs(29, 0) && bench.view->IsFocused());
    CHECK(bench.editor->FindMode() == CodeFindMode::Closed);

    // 범위를 넘으면 처음이나 마지막 줄이다. 64비트를 넘는 수도 같다.
    const auto goes = [&](StringView number, usize line) noexcept {
        return bench.Control(Key::G) && bench.TypeText(number) && bench.Tap(Key::Enter) &&
               bench.CaretIs(line, 0);
    };
    CHECK(goes("0", 0));
    CHECK(goes("999", 49));
    bench.SetCaret(0, 0);
    CHECK(goes("99999999999999999999999", 49));

    // 수가 아니면 알리고 열어 둔다. 고치면 오류가 사라진다.
    CHECK(bench.Control(Key::G) && bench.TypeText("x") && bench.Tap(Key::Enter));
    CHECK(box.HasError() && bench.CaretIs(49, 0));
    CHECK(bench.TypeText("1") && !box.HasError());
}

TEST(ToolElements_CodeEditorCloseButton) {
    CodeEditorBench bench;
    REQUIRE(bench.Start("a"));
    REQUIRE(bench.Control(Key::F));
    const float top = bench.view->GetGeometry().render.Apply({0, 0}).y;
    CHECK(top > 0 && top == bench.Find().GetDesiredSize().y);
    const Geometry& geometry = bench.Find().CloseButton().GetGeometry();
    CHECK(bench.Click(geometry.render.Apply(geometry.size * 0.5f)));
    CHECK(bench.editor->FindMode() == CodeFindMode::Closed && bench.view->IsFocused());
    CHECK(bench.view->GetGeometry().render.Apply({0, 0}).y == 0);
}

// 찾은 자리는 찾기 칸이 열린 동안만 칠하고, 고른 자리는 초점이 없어도 선택 색이다.
TEST(ToolElements_CodeEditorPaintsMatches) {
    CodeEditorBench bench;
    REQUIRE(bench.Start("ab ab\nab"));
    CodeEditorStyle style = DefaultCodeEditorStyle();
    style.searchMatch = ColorRef::Specified({0, 1, 0, 1});
    style.searchMatchOpacity = 1;
    style.selection = ColorRef::Specified({1, 0, 0, 1});
    REQUIRE(bench.editor->SetStyle(style));
    const auto count = [&](LinearColor color, float width) noexcept {
        PaintList list(bench.allocator);
        CHECK(bench.Paint() && bench.view->OnPaint(list, 0));
        usize boxes = 0;
        for (const PaintBox& box : list.Boxes()) {
            boxes += box.color == color && box.geometry.size.x == width ? 1 : 0;
        }

        return boxes;
    };
    REQUIRE(bench.Control(Key::F) && bench.TypeText("ab"));
    CHECK(count({0, 1, 0, 1}, 2 * CodeTestCell) == 3);
    CHECK(count({1, 0, 0, 1}, 2 * CodeTestCell) == 1);
    REQUIRE(bench.Tap(Key::Escape));
    CHECK(count({0, 1, 0, 1}, 2 * CodeTestCell) == 0);
}

TEST(ToolElements_CodeEditorScrollBars) {
    CodeEditorBench bench;
    REQUIRE(bench.Start("a"));
    ScrollBar& vertical = bench.editor->Bar(false);
    ScrollBar& horizontal = bench.editor->Bar(true);
    const auto shown = [](const ScrollBar& bar) noexcept {
        return bar.GetVisibility() == Visibility::Visible;
    };
    const float thickness = vertical.GetStyle().thickness;
    CHECK(!shown(vertical) && !shown(horizontal));
    CHECK(bench.view->GetGeometry().size == CodeTestViewport);

    // 열 줄은 꼭 맞는다. 긴 줄이 가로 막대를 부르면 그만큼 낮아져 세로 막대도 생긴다.
    String text(bench.allocator);
    REQUIRE(MakeRows(10, text));
    REQUIRE(bench.view->SetText(text.View()) && bench.Paint());
    CHECK(!shown(vertical) && !shown(horizontal));
    for (int32 i = 0; i < 100; ++i) {
        REQUIRE(text.TryAppend("x"));
    }

    REQUIRE(bench.view->SetText(text.View()) && bench.Paint());
    CHECK(shown(vertical) && shown(horizontal));
    CHECK(bench.view->GetGeometry().size == CodeTestViewport - Vec2(thickness, thickness));

    // 막대와 편집기가 서로 따라간다.
    bench.view->SetScrollTop(1.0e9);
    REQUIRE(bench.Paint());
    CHECK(bench.view->ScrollTop() == static_cast<double>(thickness));
    CHECK(vertical.Offset() > 0);
    const Geometry& track = horizontal.GetGeometry();
    CHECK(bench.Click(track.render.Apply({track.size.x - 1, thickness * 0.5f})));
    CHECK(bench.view->ScrollLeft() > 0 && horizontal.Offset() > 0);

    REQUIRE(bench.view->SetText("a") && bench.Paint());
    CHECK(!shown(vertical) && !shown(horizontal) && bench.view->ScrollTop() == 0);
}

} // namespace code_editor_tests_file

} // namespace rocks::ui
