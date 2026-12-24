#include <TestSupport/Test.h>
#include <UiCore/TextInputPositions.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Text/AccessibleTextWriter.h>
#include <UiFramework/Text/TextLabel.h>

#include "BasicsBench.h"

// 편집 칸이 판독기에 내주는 글이다(Docs/Design/UiToolkit 53.14.6절): 위치·단어·줄·자리, 고르기와
// 보이게 하기.

namespace rocks::ui::accessible_text_tests {

// 시험 글자는 폭이 글꼴 크기의 절반이다.
constexpr float AccessibleTextFontSize = 12.0f;
constexpr float AccessibleTextCell = 6.0f;

bool SaysText(const AccessibleTextContent& content, StringView expected) noexcept {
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

bool WordsAre(const AccessibleTextContent& content, Span<const uint32> expected) noexcept {
    if (content.words.Size() != expected.Size()) {
        return false;
    }

    for (usize i = 0; i < expected.Size(); ++i) {
        if (content.words[i] != expected[i]) {
            return false;
        }
    }

    return true;
}

// 편집 칸 하나와 초점이다.
struct AccessibleTextBench : BasicsBench {
    SharedPtr<EditableText> editor;

    bool Build(StringView text, bool multiline = false) noexcept {
        shaper = MakeShaper(allocator);
        auto made =
            SharedPtr<EditableText>::TryMake(allocator, allocator, shaper, Platform{}, multiline);
        if (!shaper || !made || !made.Value()->Initialize(text, AccessibleTextFontSize)) {
            return false;
        }

        editor = made.Value();
        return Make(editor);
    }

    bool Do(AccessibleAction action, uint32 begin, uint32 end) noexcept {
        return app.PerformAccessibleAction(editor, action,
                                           {.span = {.begin = begin, .end = end}}) &&
               Frame();
    }
};

TEST(UiFramework_AccessibleTextDescribesTheLine) {
    AccessibleTextBench bench;
    // 두 칸짜리 글자(U+1F600)가 든 글이다. 위치는 UTF-16으로 센다.
    REQUIRE(bench.Build("가 \xF0\x9F\x98\x80"
                        "b  cd"));
    AccessibleTextContent content(bench.allocator);
    auto written = bench.editor->GetAccessibleTextContent(content);
    REQUIRE(written && written.Value());
    CHECK(SaysText(content, "가 \xF0\x9F\x98\x80"
                            "b  cd"));
    CHECK(content.firstLine == 0 && content.text.Size() == 9);
    REQUIRE(content.characters.Size() == 8 && content.lines.Size() == 1);
    CHECK(content.characters[2].begin == 2 && content.characters[3].begin == 4);
    // 단어 뒤의 공백은 앞 단어에 든다.
    CHECK(content.words[0] == 0 && content.words[content.words.Size() - 1] == 7);
    const float left = content.characters[0].left;
    CHECK(content.characters[3].left == left + 3 * AccessibleTextCell);
    CHECK(content.characters[3].right == left + 4 * AccessibleTextCell);
    const Geometry& geometry = bench.editor->Label().GetGeometry();
    CHECK(left == geometry.render.Apply({0, 0}).x);
    CHECK(content.lines[0].top == geometry.render.Apply({0, 0}).y);
    CHECK(content.lines[0].bottom > content.lines[0].top);
}

// 자동으로 나뉜 줄, 줄바꿈, 끝의 빈 줄이다.
TEST(UiFramework_AccessibleTextWritesEveryLine) {
    SystemAllocator allocator;
    const SharedPtr<RichTestShaper> shaper = MakeShaper(allocator);
    TextLabel label(allocator);
    REQUIRE(shaper);
    // "ab cd\ne\n"를 폭 3.5글자에서 나눈다.
    constexpr StringView Source = "ab cd\ne\n";
    Array<text::TextCluster> clusters(allocator);
    for (usize i = 0; i < Source.ByteCount(); ++i) {
        const char letter = Source.Data()[i];
        REQUIRE(clusters.TryPushBack({.byteEnd = i + 1,
                                      .advance = letter == '\n' ? 0.0f : 10.0f,
                                      .breakAfter = letter == ' ',
                                      .hardBreak = letter == '\n',
                                      .whitespace = letter == ' '}));
    }

    REQUIRE(label.SetShapedText(Source, clusters.View(), {}, 20, false));
    REQUIRE(label.SetWrapping(35, text::TextAlignment::Left));
    AccessibleTextContent content(allocator);
    AccessibleTextWriter writer(allocator, {1, 0, 0, 1, 100, 200}, content);
    REQUIRE(writer.AddLabel(label));
    CHECK(writer.ByteCount() == Source.ByteCount());
    REQUIRE(writer.Finish(*shaper, 8, 4));
    CHECK(SaysText(content, Source) && content.anchor == 8 && content.caret == 4);
    REQUIRE(content.lines.Size() == 4 && content.characters.Size() == 8);
    CHECK(content.lines[1].begin == 3 && content.lines[2].begin == 6);
    CHECK(content.lines[3].begin == 8);
    CHECK(content.lines[1].top == 220 && content.lines[1].bottom == 240);
    // 둘째 줄의 줄바꿈은 그 줄의 끝에 폭 없이 놓인다.
    CHECK(content.characters[5].begin == 5 && content.characters[5].left == 120);
    CHECK(content.characters[5].right == 120 && content.characters[6].left == 100);
    const uint32 words[] = {0, 3, 5, 6, 7, 8};
    CHECK(WordsAre(content, words));

    // 줄을 넣지 않았거나 글 밖의 선택이면 거부한다.
    AccessibleTextContent empty(allocator);
    AccessibleTextWriter unused(allocator, {}, empty);
    CHECK(!unused.Finish(*shaper, 0, 0));
    CHECK(!writer.Finish(*shaper, 9, 0));
}

TEST(UiFramework_AccessibleTextFollowsFocus) {
    AccessibleTextBench bench;
    REQUIRE(bench.Build("one two"));
    auto documentOf = [&bench](uint32 user) noexcept {
        auto tree = bench.app.AccessibleTree(user);
        bool found = false;
        if (tree) {
            for (const AccessibleNode& node : tree.Value()) {
                found = found || static_cast<bool>(node.document);
            }
        }

        return found;
    };
    CHECK(!documentOf(0));
    REQUIRE(bench.app.SetFocus(0, *bench.editor) && bench.Frame());
    CHECK(documentOf(0) && !documentOf(1));
    // 비밀번호 칸은 내주지 않고 받지도 않는다.
    REQUIRE(bench.editor->SetPassword(true) && bench.Frame());
    CHECK(!documentOf(0) && !bench.Do(AccessibleAction::SelectText, 0, 3));
    CHECK(!bench.Do(AccessibleAction::RevealText, 0, 3));
}

TEST(UiFramework_AccessibleTextSelects) {
    AccessibleTextBench bench;
    REQUIRE(bench.Build("가나 다라"));
    REQUIRE(bench.app.SetFocus(0, *bench.editor) && bench.Frame());
    uint64 revision = bench.editor->AccessibleTextRevision();
    auto changed = [&]() noexcept {
        const uint64 before = revision;
        revision = bench.editor->AccessibleTextRevision();
        return revision != before;
    };
    CHECK(bench.Do(AccessibleAction::SelectText, 3, 5));
    CHECK(bench.editor->SelectedText() == "다라" && changed());
    REQUIRE(bench.Frame());
    CHECK(!changed());
    // 거꾸로 된 구간과 글 밖은 지금 글 안으로 맞춘다. 읽기 전용이어도 고른다.
    bench.editor->SetReadOnly(true);
    CHECK(bench.Do(AccessibleAction::SelectText, 4, 1));
    CHECK(bench.editor->SelectedText().IsEmpty() && changed());
    CHECK(bench.Do(AccessibleAction::SelectText, 1, 100));
    CHECK(bench.editor->SelectedText() == "나 다라" && changed());
    bench.editor->SetReadOnly(false);
    REQUIRE(bench.editor->SetText("다른"));
    CHECK(changed());
    // 조합 중에는 고르지 않는다. 조합 글자는 보이는 대로 읽힌다.
    bench.editor->BeginComposition();
    const char16_t composed[] = {u'글'};
    bench.editor->SetText(2, 0, composed);
    CHECK(changed() && !bench.Do(AccessibleAction::SelectText, 0, 1));
    REQUIRE(bench.Frame());
    AccessibleTextContent content(bench.allocator);
    REQUIRE(bench.editor->GetAccessibleTextContent(content));
    CHECK(SaysText(content, "다른글"));
    bench.editor->EndComposition();
    CHECK(bench.editor->GetText() == "다른글");
}

// 화면 밖의 글자를 caret은 두고 스크롤만 해서 보인다. 꺼진 칸도 된다.
TEST(UiFramework_AccessibleTextReveals) {
    AccessibleTextBench bench;
    // 칸은 폭 100(글자 약 16개)이고 글은 60글자다.
    REQUIRE(bench.Build("012345678901234567890123456789012345678901234567890123456789"));
    bench.editor->MoveCaret(0, false);
    REQUIRE(bench.Frame());
    auto isShown = [&bench](usize character) noexcept {
        AccessibleTextContent content(bench.allocator);
        if (!bench.editor->GetAccessibleTextContent(content)) {
            return false;
        }

        const Box2<float> box = bench.editor->GetGeometry().WindowBounds().Value();
        return content.characters[character].left >= box.min.x &&
               content.characters[character].right <= box.max.x;
    };
    CHECK(isShown(0) && !isShown(40));
    bench.editor->SetEnabled(false);
    CHECK(!bench.Do(AccessibleAction::SelectText, 40, 42));
    (void)bench.Do(AccessibleAction::RevealText, 40, 42);
    CHECK(isShown(40) && isShown(41) && !isShown(0));
    (void)bench.Do(AccessibleAction::RevealText, 3, 4);
    CHECK(isShown(3) && !isShown(40));
    // 다 들어가지 않으면 처음을 보인다.
    (void)bench.Do(AccessibleAction::RevealText, 10, 50);
    CHECK(isShown(10) && !isShown(49) && bench.editor->SelectedText().IsEmpty());
}

} // namespace rocks::ui::accessible_text_tests
