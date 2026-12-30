#include "CodeViewTestBench.h"

// 코드 편집기의 들여쓰기·괄호·주석 시험이다(Docs/Design/UiToolkit 53.13.5절의 표).

namespace rocks::ui {

namespace code_view_typing_tests_file {

using namespace code_tests;
using input::Key;

struct TypingBench : CodeViewBench {
    bool Start(StringView text, CodeIndentStyle indent = {}, bool readOnly = false) noexcept {
        return Make(text, {.tokenizer = MakeTokenizer(allocator),
                           .indent = indent,
                           .readOnly = readOnly}) &&
               Focus();
    }

    // before의 caret에서 key를 누르면 after가 되고, 한 번 되돌리면 before다.
    bool Turns(StringView before, CodePosition caret, input::Key key, StringView after,
               CodePosition moved) noexcept {
        if (!view->SetText(before)) {
            return false;
        }

        SetCaret(caret.line, caret.column);
        const bool turned = Tap(key) && Is(after) && CaretIs(moved.line, moved.column);
        return turned && view->Undo() && Is(before) && CaretIs(caret.line, caret.column);
    }

    bool Types(StringView before, CodePosition caret, StringView typed, StringView after,
               CodePosition moved) noexcept {
        if (!view->SetText(before)) {
            return false;
        }

        SetCaret(caret.line, caret.column);
        return TypeText(typed) && Is(after) && CaretIs(moved.line, moved.column);
    }
};

TEST(ToolElements_CodeViewTabFillsToStop) {
    TypingBench bench;
    REQUIRE(bench.Start(""));
    CHECK(bench.Turns("ab", {0, 0}, Key::Tab, "    ab", {0, 4}));
    CHECK(bench.Turns("ab", {0, 1}, Key::Tab, "a   b", {0, 4}));
    CHECK(bench.Turns("한b", {0, 3}, Key::Tab, "한  b", {0, 5}));
    CHECK(bench.view->IsFocused());

    TypingBench tabs;
    REQUIRE(tabs.Start("", {.width = 2, .useTabs = true}));
    CHECK(tabs.Turns("ab", {0, 1}, Key::Tab, "a\tb", {0, 2}));
}

TEST(ToolElements_CodeViewIndentsSelectedLines) {
    TypingBench bench;
    REQUIRE(bench.Start("a\n  b\n    c\nd"));
    bench.view->Select({{0, 0}, {2, 5}});
    CHECK(bench.Tap(Key::Tab));
    CHECK(bench.Is("    a\n    b\n        c\nd"));
    CHECK(bench.SelectionIs({0, 4}, {2, 9}) && bench.changes == 1);
    CHECK(bench.Shift(Key::Tab));
    CHECK(bench.Is("a\nb\n    c\nd") && bench.SelectionIs({0, 0}, {2, 5}));
    CHECK(bench.view->Undo() && bench.view->Undo());
    CHECK(bench.Is("a\n  b\n    c\nd") && bench.SelectionIs({0, 0}, {2, 5}));

    // 다음 줄 맨 앞에서 끝난 선택은 그 줄을 들이지 않는다.
    bench.view->Select({{3, 0}, {2, 0}});
    CHECK(bench.Tap(Key::Tab));
    CHECK(bench.Is("a\n  b\n        c\nd") && bench.SelectionIs({3, 0}, {2, 4}));
}

TEST(ToolElements_CodeViewOutdentsCaretLine) {
    TypingBench bench;
    REQUIRE(bench.Start("      a"));
    bench.SetCaret(0, 6);
    CHECK(bench.Shift(Key::Tab) && bench.Is("    a") && bench.CaretIs(0, 4));
    CHECK(bench.Shift(Key::Tab) && bench.Is("a") && bench.CaretIs(0, 0));
    const int32 changes = bench.changes;
    // 더 내어 쓸 것이 없으면 글이 바뀌지 않는다.
    CHECK(bench.Shift(Key::Tab) && bench.Is("a") && bench.changes == changes);

    TypingBench tabs;
    REQUIRE(tabs.Start("\t\ta", {.useTabs = true}));
    tabs.SetCaret(0, 3);
    CHECK(tabs.Shift(Key::Tab) && tabs.Is("\ta") && tabs.CaretIs(0, 2));
    CHECK(tabs.Tap(Key::Home) && tabs.CaretIs(0, 1));
}

TEST(ToolElements_CodeViewEnterKeepsIndent) {
    TypingBench bench;
    REQUIRE(bench.Start(""));
    // 첫 줄부터 잇는다.
    CHECK(bench.Turns("  ab", {0, 4}, Key::Enter, "  ab\n  ", {1, 2}));
    CHECK(bench.Turns("  a b", {0, 3}, Key::Enter, "  a\n  b", {1, 2}));
    // 줄 처음에서 나누면 뒤 줄의 들여쓰기는 그대로다.
    CHECK(bench.Turns("  ab", {0, 0}, Key::Enter, "\n  ab", {1, 0}));
    CHECK(bench.Turns("if {", {0, 4}, Key::Enter, "if {\n    ", {1, 4}));
    CHECK(bench.Turns("} else {", {0, 8}, Key::Enter, "} else {\n    ", {1, 4}));
    CHECK(bench.Turns("{ a }", {0, 5}, Key::Enter, "{ a }\n", {1, 0}));
    // 짝이 되는 '}'는 그다음 줄로 내린다.
    CHECK(bench.Turns("  {}", {0, 3}, Key::Enter, "  {\n    \n  }", {1, 4}));
    CHECK(bench.Turns("{ a; }", {0, 1}, Key::Enter, "{\n    a;\n}", {1, 4}));
    CHECK(bench.Turns("{ {} }", {0, 1}, Key::Enter, "{\n    {}\n}", {1, 4}));
    // 문자열과 주석 안의 괄호는 세지 않는다.
    CHECK(bench.Turns("s = \"{\";", {0, 8}, Key::Enter, "s = \"{\";\n", {1, 0}));
    CHECK(bench.Turns("// {", {0, 4}, Key::Enter, "// {\n", {1, 0}));

    // 선택은 줄바꿈으로 바뀐다.
    REQUIRE(bench.view->SetText("  one\ntwo {x} three"));
    bench.view->Select({{0, 4}, {1, 7}});
    CHECK(bench.Tap(Key::Enter));
    CHECK(bench.Is("  on\n  three") && bench.CaretIs(1, 2));
}

TEST(ToolElements_CodeViewClosesBrackets) {
    TypingBench bench;
    REQUIRE(bench.Start(""));
    CHECK(bench.Types("", {0, 0}, "(", "()", {0, 1}));
    CHECK(bench.Types("a b", {0, 1}, "[", "a[] b", {0, 2}));
    // 뒤에 글자가 있으면 넣지 않는다.
    CHECK(bench.Types("ab", {0, 1}, "(", "a(b", {0, 2}));
    // 뒤가 닫는 괄호면 짝이 모자랄 때만 넣지 않는다.
    CHECK(bench.Types("()", {0, 1}, "(", "(())", {0, 2}));
    CHECK(bench.Types(")", {0, 0}, "(", "()", {0, 1}));
    CHECK(bench.Types(")", {0, 0}, "[", "[])", {0, 1}));
    // 주석 안의 ')'는 짝으로 세지 않는다.
    CHECK(bench.Types("() // )", {0, 1}, "(", "(()) // )", {0, 2}));

    // 닫는 괄호는 있는 것을 넘어간다.
    CHECK(bench.Types("", {0, 0}, "(a)", "(a)", {0, 3}));
    CHECK(bench.Types("a]", {0, 1}, ")", "a)]", {0, 2}));
}

TEST(ToolElements_CodeViewErasesBracketPair) {
    TypingBench bench;
    REQUIRE(bench.Start(""));
    CHECK(bench.Turns("a{}b", {0, 2}, Key::Backspace, "ab", {0, 1}));
    CHECK(bench.Turns("(]", {0, 1}, Key::Backspace, "]", {0, 0}));
    CHECK(bench.Turns("()", {0, 2}, Key::Backspace, "(", {0, 1}));
}

TEST(ToolElements_CodeViewTogglesComments) {
    TypingBench bench;
    REQUIRE(bench.Start("    a\n\n      // b\n  c"));
    // 하나라도 주석이 아니면 모두 켜고, 가장 얕은 줄의 탭 자리에 놓는다. 빈 줄은 건너뛴다.
    bench.view->Select({{0, 5}, {2, 7}});
    CHECK(bench.Control(Key::Slash));
    CHECK(bench.Is("    // a\n\n    //   // b\n  c"));
    CHECK(bench.SelectionIs({0, 8}, {2, 10}) && bench.changes == 1);
    CHECK(bench.Control(Key::Slash));
    // 표지 뒤의 공백 하나까지 지운다.
    CHECK(bench.Is("    a\n\n      // b\n  c"));
    CHECK(bench.SelectionIs({0, 5}, {2, 7}));
    CHECK(bench.view->Undo() && bench.view->Undo());
    CHECK(bench.Is("    a\n\n      // b\n  c"));

    // 선택 없이 켜면 다음 줄로 간다. 끄면 그 자리에 있다.
    bench.SetCaret(0, 5);
    CHECK(bench.Control(Key::Slash));
    CHECK(bench.Is("    // a\n\n      // b\n  c") && bench.CaretIs(1, 0));
    CHECK(bench.Control(Key::Slash) && bench.CaretIs(2, 0));
    bench.SetCaret(2, 10);
    CHECK(bench.Control(Key::Slash));
    CHECK(bench.Is("    // a\n\n      b\n  c") && bench.CaretIs(2, 7));
}

TEST(ToolElements_CodeViewReadOnlyKeepsLayout) {
    TypingBench bench;
    REQUIRE(bench.Start("{}\nb", {}, true));
    CHECK(!bench.view->CanToggleComment());
    bench.view->Select({{0, 0}, {1, 1}});
    (void)bench.Control(Key::Slash);
    (void)bench.Tap(Key::Enter);
    bench.SetCaret(0, 1);
    REQUIRE(bench.TypeText("(}"));
    (void)bench.Tap(Key::Backspace);
    CHECK(bench.Is("{}\nb") && bench.changes == 0 && bench.CaretIs(0, 1));
}

// 토큰기가 없으면 주석 글자를 모르므로 키를 넘긴다.
TEST(ToolElements_CodeViewNeedsCommentMarker) {
    CodeViewBench bench;
    REQUIRE(bench.Make("a"));
    REQUIRE(bench.Focus());
    CHECK(!bench.view->CanToggleComment());
    (void)bench.Control(Key::Slash);
    CHECK(bench.Is("a"));
}

} // namespace code_view_typing_tests_file

} // namespace rocks::ui
