#include "CodeViewTestBench.h"

#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/TextInputPositions.h>

// 코드 편집기의 한글·일본어 조합 시험이다(Docs/Design/UiToolkit 53.13.4·53.13.8절).

namespace rocks::ui {

namespace code_view_composition_tests_file {

using namespace code_tests;

// 창의 조합 기록이 문맥을 부르는 순서를 흉내 낸다(TextInputSession::Apply).
class ScriptedInput {
public:
    explicit ScriptedInput(CodeView& view) noexcept : context_(view) {
    }

    void Compose(StringView text) noexcept {
        Begin();
        Put(text);
        context_.UpdateCompositionRange(begin_, length_);
        context_.SetSelection(begin_ + length_, 0);
    }

    void Commit(StringView text) noexcept {
        Begin();
        Put(text);
        context_.SetSelection(begin_ + length_, 0);
        composing_ = false;
        context_.EndComposition();
    }

    void Cancel() noexcept {
        Commit({});
    }

    bool SelectionIs(uint32 begin, uint32 length) const noexcept {
        uint32 first = 0;
        uint32 count = 0;
        context_.GetSelection(first, count);
        return first == begin && count == length;
    }

    bool TextIs(StringView expected) const noexcept {
        SystemAllocator allocator;
        Array<char16_t> text(allocator);
        Array<char16_t> wanted(allocator);
        if (!context_.GetText(0, context_.GetTextLength(), text) ||
            !text_input::AppendUtf16(expected, wanted) || text.Size() != wanted.Size()) {
            return false;
        }

        for (usize i = 0; i < text.Size(); ++i) {
            if (text[i] != wanted[i]) {
                return false;
            }
        }

        return true;
    }

private:
    void Begin() noexcept {
        if (!composing_) {
            context_.GetSelection(begin_, length_);
            composing_ = true;
            context_.BeginComposition();
        }
    }

    void Put(StringView text) noexcept {
        SystemAllocator allocator;
        Array<char16_t> units(allocator);
        CHECK(text_input::AppendUtf16(text, units));
        context_.SetText(begin_, length_, units.View());
        length_ = static_cast<uint32>(units.Size());
    }

    TextInputContext& context_;
    uint32 begin_ = 0;
    uint32 length_ = 0;
    bool composing_ = false;
};

TEST(ToolElements_CodeViewComposesInOneStep) {
    CodeViewBench bench;
    REQUIRE(bench.Make("a\n각b\nc"));
    REQUIRE(bench.Focus());
    bench.SetCaret(1, 3);
    ScriptedInput ime(*bench.view);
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
    ScriptedInput ime(*bench.view);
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
    ScriptedInput ime(*bench.view);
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
    ScriptedInput ime(*bench.view);
    bench.view->Select({{0, 1}, {1, 1}});
    ime.Compose("ㅎ");
    ime.Cancel();
    CHECK(bench.Is("one\ntwo") && bench.SelectionIs({0, 1}, {1, 1}));
    CHECK(bench.changes == 0 && !bench.view->Document().CanUndo());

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
    ScriptedInput ime(*bench.view);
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
    ScriptedInput ime(*bench.view);
    ime.Compose("가");
    REQUIRE(bench.Click(bench.At(0, 1)));
    CHECK(!bench.view->IsComposing() && bench.Is("abcd가"));
    CHECK(bench.CaretIs(0, 1) && bench.changes == 1);

    // 초점을 잃을 때도 확정한 뒤 알린다.
    ScriptedInput next(*bench.view);
    next.Compose("나");
    REQUIRE(bench.app.SetFocus(0, SharedPtr<Element>{}));
    CHECK(bench.Is("a나bcd가") && bench.changes == 2 && bench.commits == 1);
}

TEST(ToolElements_CodeViewReadOnlyRefusesComposition) {
    CodeViewBench bench;
    REQUIRE(bench.Make("a", {.readOnly = true}));
    REQUIRE(bench.Focus());
    CHECK(!bench.view->AllowsInputMethod() && bench.view->IsReadOnly());
    ScriptedInput ime(*bench.view);
    ime.Commit("가");
    CHECK(bench.Is("a") && bench.changes == 0);
}

} // namespace code_view_composition_tests_file

} // namespace rocks::ui
