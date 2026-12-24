#include "CodeViewTestBench.h"
#include "ScriptedTextInput.h"

// 코드 편집기가 판독기에 내주는 글이다(Docs/Design/UiToolkit 53.14.6절): 보이는 줄만, 문서 줄
// 번호와 함께 준다.

namespace rocks::ui::code_view_accessibility_tests {

using namespace code_tests;

bool Says(const AccessibleTextContent& content, StringView expected) noexcept {
    SystemAllocator allocator;
    Array<char16_t> wanted(allocator);
    if (!text_input::AppendUtf16(expected, wanted) || wanted.Size() != content.text.Size()) {
        return false;
    }

    for (usize i = 0; i < wanted.Size(); ++i) {
        if (wanted[i] != content.text[i]) {
            return false;
        }
    }

    return true;
}

bool Read(const CodeViewBench& bench, AccessibleTextContent& content) noexcept {
    auto read = bench.view->GetAccessibleTextContent(content);
    return read && read.Value();
}

bool Ask(CodeViewBench& bench, AccessibleAction action, const AccessibleTextSpan& span) noexcept {
    return bench.app.PerformAccessibleAction(bench.view, action, {.span = span}) && bench.Paint();
}

TEST(ToolElements_CodeViewDescribesVisibleLines) {
    CodeViewBench bench;
    String rows(bench.allocator);
    REQUIRE(MakeRows(40, rows) && bench.Make(rows.View()));
    AccessibleTextContent top(bench.allocator);
    REQUIRE(Read(bench, top));
    CHECK(Says(top, "row 0\nrow 1\nrow 2\nrow 3\nrow 4\nrow 5\nrow 6\nrow 7\nrow 8\nrow 9"));
    CHECK(top.firstLine == 0 && top.lines.Size() == 10 && top.caret == 0);
    CHECK(top.lines[1].begin == 6 && top.lines[1].top == CodeTestLine);
    CHECK(top.characters[6].left == CodeTestTextLeft);
    CHECK(top.characters[6].right == CodeTestTextLeft + CodeTestCell);
    // 스크롤하면 그 줄들이고, 화면 위의 caret은 처음에 놓인다.
    bench.view->SetScrollTop(20 * CodeTestLine);
    REQUIRE(bench.Paint());
    AccessibleTextContent middle(bench.allocator);
    REQUIRE(Read(bench, middle));
    CHECK(middle.firstLine == 20 && middle.lines.Size() == 10 && middle.caret == 0);
    CHECK(middle.lines[0].top == 0 && middle.text.Size() == 10 * 7 - 1);
    // 스크롤만으로는 문서 안의 선택이 그대로다.
    CHECK(top.selectionVersion != 0 && middle.selectionVersion == top.selectionVersion);
    // 앞에서 읽은 위치도 읽은 때의 첫 줄로 찾는다.
    CHECK(Ask(bench, AccessibleAction::SelectText, {.firstLine = 0, .begin = 6, .end = 9}));
    CHECK(bench.SelectionIs({1, 0}, {1, 3}));
    CHECK(Ask(bench, AccessibleAction::SelectText, {.firstLine = 20, .begin = 7, .end = 14}));
    CHECK(bench.SelectionIs({21, 0}, {22, 0}));
    CHECK(Ask(bench, AccessibleAction::SelectText, {.firstLine = 39, .begin = 2, .end = 90}));
    CHECK(bench.SelectionIs({39, 2}, {39, 6}));
    // 화면 아래의 caret은 끝에 놓인다.
    bench.view->SetScrollTop(0);
    REQUIRE(bench.Paint());
    AccessibleTextContent above(bench.allocator);
    REQUIRE(Read(bench, above));
    CHECK(above.caret == above.text.Size() && above.anchor == above.text.Size());
    CHECK(above.selectionVersion != top.selectionVersion);
    CHECK(Ask(bench, AccessibleAction::RevealText, {.firstLine = 30, .begin = 0, .end = 1}));
    CHECK(bench.view->ScrollTop() == 21 * CodeTestLine && bench.SelectionIs({39, 2}, {39, 6}));
}

TEST(ToolElements_CodeViewDescribesTabsAndComposition) {
    CodeViewBench bench;
    REQUIRE(bench.Make("\tab\n각b") && bench.Focus());
    AccessibleTextContent content(bench.allocator);
    REQUIRE(Read(bench, content));
    CHECK(Says(content, "\tab\n각b"));
    // 편 탭은 글자 하나다.
    CHECK(content.characters.Size() == 6 && content.characters[1].begin == 1);
    CHECK(content.characters[0].left == CodeTestTextLeft);
    CHECK(content.characters[0].right == content.characters[1].left);
    CHECK(content.characters[1].left > CodeTestTextLeft + CodeTestCell);
    // 줄바꿈은 줄 끝에 폭 없이 놓인다.
    CHECK(content.characters[3].left == content.characters[2].right);
    CHECK(content.characters[3].right == content.characters[3].left);
    bench.SetCaret(1, 3);
    uint64 revision = bench.view->AccessibleTextRevision();
    ScriptedTextInput ime(*bench.view);
    ime.Compose("하");
    REQUIRE(bench.Paint());
    CHECK(bench.view->AccessibleTextRevision() != revision);
    revision = bench.view->AccessibleTextRevision();
    // 길이가 같은 조합 글자로 바뀌어도 안다.
    ime.Compose("한");
    REQUIRE(bench.Paint());
    CHECK(bench.view->AccessibleTextRevision() != revision);
    AccessibleTextContent composed(bench.allocator);
    REQUIRE(Read(bench, composed));
    CHECK(Says(composed, "\tab\n각한b") && composed.caret == 6);
    CHECK(!Ask(bench, AccessibleAction::SelectText, {.begin = 0, .end = 1}));
    ime.Commit("한");
    CHECK(Ask(bench, AccessibleAction::SelectText, {.begin = 0, .end = 1}));
    CHECK(bench.SelectionIs({0, 0}, {0, 1}));
}

} // namespace rocks::ui::code_view_accessibility_tests
