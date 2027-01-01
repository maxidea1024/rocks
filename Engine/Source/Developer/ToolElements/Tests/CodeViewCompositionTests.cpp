#include "../../../Runtime/UiFramework/Tests/TextInputTestSupport.h"
#include "CodeViewTestBench.h"
#include "ScriptedTextInput.h"

#include <UiCore/Styles/CoreStyles.h>

// 코드 편집기의 한글·일본어 조합 시험이다(Docs/Design/UiToolkit 53.13.4·53.13.8절).

namespace rocks::ui {

namespace code_view_composition_tests_file {

using namespace code_tests;

TEST(ToolElements_CodeViewComposesInOneStep) {
    CodeViewBench bench;
    REQUIRE(bench.Make("a\n각b\nc"));
    REQUIRE(bench.Focus());
    bench.SetCaret(1, 3);
    ScriptedTextInput ime(*bench.view);
    // 문맥의 글은 caret 줄 하나다. 위치는 UTF-16 단위다.
    CHECK(ime.TextIs("각b") && ime.SelectionIs(1, 0));

    ime.Compose("ㄱ");
    ime.Compose("가");
    REQUIRE(bench.Paint());
    CHECK(bench.view->IsComposing() && ime.TextIs("각가b") && ime.SelectionIs(2, 0));
    CHECK(bench.Is("a\n각b\nc") && bench.changes == 0);
    // caret은 조합한 글자 뒤에 보인다.
    CHECK(bench.view->CaretBox()->min.x == CodeTestTextLeft + 2 * CodeTestCell);
    Box2<float> bounds;
    REQUIRE(bench.view->GetTextBounds(1, 1, bounds));
    CHECK(bounds.min == Vec2(CodeTestTextLeft + CodeTestCell, CodeTestLine));
    CHECK(bounds.max == Vec2(CodeTestTextLeft + 2 * CodeTestCell, 2 * CodeTestLine));

    ime.Commit("가");
    REQUIRE(bench.Paint());
    CHECK(!bench.view->IsComposing() && bench.Is("a\n각가b\nc"));
    CHECK(bench.CaretIs(1, 6) && bench.changes == 1);
    // 앞 글자와 앞 byte가 같은 글자를 이어 넣어도 글자가 잘리지 않는다.
    ime.Commit("각");
    CHECK(bench.Is("a\n각가각b\nc"));
    // 이어서 조합한 글자는 한 번에 되돌린다.
    CHECK(bench.view->Undo() && bench.Is("a\n각b\nc") && bench.CaretIs(1, 3));
}

TEST(ToolElements_CodeViewComposesOverSelection) {
    CodeViewBench bench;
    REQUIRE(bench.Make("abcd"));
    REQUIRE(bench.Focus());
    bench.view->Select({{0, 3}, {0, 1}});
    ScriptedTextInput ime(*bench.view);
    CHECK(ime.SelectionIs(1, 2));
    ime.Compose("가");
    CHECK(ime.TextIs("a가d") && bench.Is("abcd"));
    ime.Commit("가");
    CHECK(bench.Is("a가d") && bench.CaretIs(0, 4));
    CHECK(bench.view->Undo() && bench.Is("abcd"));
    CHECK(bench.SelectionIs({0, 3}, {0, 1}));
}

// 여러 줄을 고른 채 조합하면 그 선택은 처음부터 지워진 것으로 보인다.
TEST(ToolElements_CodeViewComposesOverLines) {
    CodeViewBench bench;
    REQUIRE(bench.Make("one\ntwo\nthree\nfour"));
    REQUIRE(bench.Focus());
    bench.view->Select({{0, 1}, {2, 2}});
    ScriptedTextInput ime(*bench.view);
    CHECK(ime.TextIs("oree") && ime.SelectionIs(1, 0));
    // 알린 선택을 그대로 되돌려 받아도 여러 줄 선택이 남는다.
    bench.view->SetSelection(1, 0);
    CHECK(bench.SelectionIs({0, 1}, {2, 2}));

    ime.Compose("ㅎ");
    ime.Compose("하");
    REQUIRE(bench.Paint());
    CHECK(ime.TextIs("o하ree") && bench.changes == 0);
    CHECK(bench.view->Document().LineCount() == 2);
    ime.Commit("한");
    REQUIRE(bench.Paint());
    CHECK(bench.Is("o한ree\nfour") && bench.CaretIs(0, 4) && bench.changes == 1);
    CHECK(bench.view->Undo());
    CHECK(bench.Is("one\ntwo\nthree\nfour") && bench.SelectionIs({0, 1}, {2, 2}));
    CHECK(!bench.view->Document().CanUndo());
}

TEST(ToolElements_CodeViewCancelsComposition) {
    CodeViewBench bench;
    REQUIRE(bench.Make("one\ntwo"));
    REQUIRE(bench.Focus());
    ScriptedTextInput ime(*bench.view);
    bench.view->Select({{0, 1}, {1, 1}});
    ime.Compose("ㅎ");
    ime.Cancel();
    CHECK(bench.Is("one\ntwo") && bench.SelectionIs({0, 1}, {1, 1}));
    CHECK(bench.changes == 0 && !bench.view->Document().CanUndo());
    // 조합이 잠시 치운 줄은 편집이 아니다.
    ime.Compose("ㅎ");
    CHECK(!bench.view->Document().IsModified());
    ime.Cancel();
    CHECK(!bench.view->Document().IsModified());

    // 앱이 글을 바꾸면 조합을 버린다.
    ime.Compose("ㅎ");
    REQUIRE(bench.view->SetText("new"));
    CHECK(!bench.view->IsComposing() && bench.Is("new"));
}

// 조합 중인 줄도 그 줄의 시작 state로 색을 정하고, 다음 줄은 확정할 때까지 그대로다.
TEST(ToolElements_CodeViewKeepsColorsWhileComposing) {
    CodeViewBench bench;
    SharedPtr<const CodeTokenizer> tokenizer = MakeTokenizer(bench.allocator);
    REQUIRE(bench.Make("/* a\nb */ int c;", {.tokenizer = tokenizer}));
    REQUIRE(bench.Focus());
    bench.SetCaret(1, 1);
    CodeEditorStyle style = DefaultCodeEditorStyle();
    style.syntax.comment = ColorRef::Specified({0, 1, 0, 1});
    REQUIRE(bench.view->SetStyle(style));
    bench.shaper->shapeCalls = 0;
    ScriptedTextInput ime(*bench.view);
    ime.Compose("가");
    REQUIRE(bench.Paint());
    // 조합하는 줄 하나만 다시 셰이핑한다.
    CHECK(bench.shaper->shapeCalls == 1);
    CHECK(bench.shaper->last.View() == "b가 */ int c;");
    ime.Commit("가");
    CHECK(bench.Is("/* a\nb가 */ int c;"));
}

// 조합 중 누름은 만들던 글자를 확정한 뒤 처리한다.
TEST(ToolElements_CodeViewPressCommitsComposition) {
    CodeViewBench bench;
    REQUIRE(bench.Make("abcd"));
    REQUIRE(bench.Focus());
    bench.SetCaret(0, 4);
    ScriptedTextInput ime(*bench.view);
    ime.Compose("가");
    REQUIRE(bench.Click(bench.At(0, 1)));
    CHECK(!bench.view->IsComposing() && bench.Is("abcd가"));
    CHECK(bench.CaretIs(0, 1) && bench.changes == 1);

    // 초점을 잃을 때도 확정한 뒤 알린다.
    ScriptedTextInput next(*bench.view);
    next.Compose("나");
    REQUIRE(bench.app.SetFocus(0, SharedPtr<Element>{}));
    CHECK(bench.Is("a나bcd가") && bench.changes == 2 && bench.commits == 1);
}

// 다른 사용자가 텍스트 입력을 가져가면 만들던 글자를 확정하고, 돌려받으면 다시 켠다. 초점은
// 그대로다.
TEST(ToolElements_CodeViewYieldsTextInputToOwner) {
    constexpr uint32 OtherUser = 5;
    CodeViewBench bench;
    auto service = SharedPtr<CompletingTextInput>::TryMake(bench.allocator);
    REQUIRE(service);
    REQUIRE(bench.app.SetTextInputService(service.Value()));
    REQUIRE(bench.Make("ab"));
    REQUIRE(bench.Focus());
    REQUIRE(service.Value()->active == bench.view.Get());
    bench.SetCaret(0, 2);
    ScriptedTextInput ime(*bench.view);
    ime.Compose("가");
    REQUIRE(bench.app.SetTextInputOwner(OtherUser));
    CHECK(bench.Is("ab가") && !bench.view->IsComposing());
    CHECK(service.Value()->active == nullptr && service.Value()->cancels == 0);
    CHECK(bench.view->IsFocused());
    REQUIRE(bench.app.SetTextInputOwner({}));
    CHECK(service.Value()->active == bench.view.Get());
}

// 문맥 메뉴가 포커스를 쥔 동안 주인이 바뀌면 칸은 알림을 받지 못한다. 메뉴가 닫히며 포커스가
// 돌아올 때 놓는다.
TEST(ToolElements_CodeViewYieldsTextInputWhenItsMenuCloses) {
    constexpr uint32 OtherUser = 5;
    CodeViewBench bench;
    auto service = SharedPtr<CompletingTextInput>::TryMake(bench.allocator);
    REQUIRE(service);
    REQUIRE(bench.app.SetTextInputService(service.Value()));
    REQUIRE(bench.Make("one two"));
    REQUIRE(bench.Focus());
    PointerEvent press{PointerEventType::Down, bench.At(0, 1)};
    press.button = input::MouseButton::Right;
    PointerEvent release = press;
    release.type = PointerEventType::Up;
    REQUIRE(bench.Send(press) && bench.Send(release));
    REQUIRE(bench.view->IsContextMenuOpen());
    REQUIRE(service.Value()->active == bench.view.Get());

    REQUIRE(bench.app.SetTextInputOwner(OtherUser));
    bench.app.DismissPopups();
    CHECK(!bench.view->IsContextMenuOpen() && bench.view->IsFocused());
    CHECK(service.Value()->active == nullptr);
    REQUIRE(bench.app.SetTextInputOwner({}));
    CHECK(service.Value()->active == bench.view.Get());
}

TEST(ToolElements_CodeViewReadOnlyRefusesComposition) {
    CodeViewBench bench;
    REQUIRE(bench.Make("a", {.readOnly = true}));
    REQUIRE(bench.Focus());
    CHECK(!bench.view->AllowsInputMethod() && bench.view->IsReadOnly());
    ScriptedTextInput ime(*bench.view);
    ime.Commit("가");
    CHECK(bench.Is("a") && bench.changes == 0);
}

} // namespace code_view_composition_tests_file

} // namespace rocks::ui
