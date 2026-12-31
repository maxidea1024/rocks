#include "../Private/AssistantAnswer.h"
#include "../Private/AssistantFinder.h"
#include "AssistantBlockScene.h"

#include <UiCore/Geometry.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/Markdown/MarkdownView.h>
#include <UiFramework/Text/RichText/RichText.h>

// 대화 안 찾기의 시험이다(Docs/Design/EditorAgent 1.2.4절): 화면에 없는 말까지 세기, 앞뒤로 가기,
// 처음 고를 자리, 글이 늘어난 뒤 고른 것 지키기, 마크다운을 푼 글과 칩의 자리, 그만두기.

namespace rocks::editor {

namespace assistant_finder_tests_file {

using Parts = Array<AssistantSaid::Part>;

struct FinderScene {
    bool Say(AgentChatEntryKind kind, StringView text) noexcept {
        AgentChatEntry entry(scene.allocator);
        entry.number = entries.Size() + 1;
        entry.kind = kind;
        return entry.text.TryAssign(text) && entries.TryPushBack(Move(entry));
    }

    bool Update(uint64 from) noexcept {
        return static_cast<bool>(finder.Update(entries.View(), from));
    }

    bool Shows(uint32 current, uint32 total) const noexcept {
        const Optional<ui::SearchResultInfo> result = finder.Result();
        return result && result->current == current && result->total == total;
    }

    // text를 보이는 요소다.
    SharedPtr<ui::RichText> Show(StringView text) noexcept {
        return scene.parts.Selectable(text, {.size = 8.0f}, {});
    }

    assistant_test::BlockScene scene;
    Array<AgentChatEntry> entries{scene.allocator};
    AssistantFinder finder{scene.allocator};
};

StringView Selected(const ui::RichText& rich) noexcept {
    usize begin = 0;
    usize end = 0;
    rich.GetSelection(begin, end);
    return rich.GetPlainText().SliceBytes(begin, end - begin);
}

usize Painted(const ui::RichText& rich) noexcept {
    usize painted = 0;
    for (const ui::LabelDecoration& decoration : rich.Label()->Decorations()) {
        painted += decoration.highlight.HasValue() ? 1 : 0;
    }

    return painted;
}

} // namespace assistant_finder_tests_file

using namespace assistant_finder_tests_file;

// 화면에 없는 말도 대소문자를 가리지 않고 센다. 생각과 도구는 세지 않는다. 끝에서는 처음으로 간다.
TEST(AssistantFinder_CountsTheWholeChatAndWraps) {
    FinderScene scene;
    REQUIRE(scene.Say(AgentChatEntryKind::User, "Light and light"));
    REQUIRE(scene.Say(AgentChatEntryKind::Thought, "light"));
    REQUIRE(scene.Say(AgentChatEntryKind::Answer, "a **LIG**HT"));
    CHECK(!scene.finder.Result() && scene.finder.CurrentEntry() == 0);

    scene.finder.SetText("light");
    REQUIRE(scene.Update(1));
    CHECK(scene.Shows(1, 3) && scene.finder.CurrentEntry() == 1);
    CHECK(scene.finder.Step(true) && scene.Shows(2, 3));
    CHECK(scene.finder.Step(true) && scene.Shows(3, 3) && scene.finder.CurrentEntry() == 3);
    CHECK(scene.finder.Step(true) && scene.Shows(1, 3));
    CHECK(scene.finder.Step(false) && scene.Shows(3, 3));

    scene.finder.SetText("lights");
    REQUIRE(scene.Update(1));
    CHECK(scene.Shows(0, 0) && !scene.finder.Step(true) && scene.finder.CurrentEntry() == 0);

    scene.finder.SetText("");
    REQUIRE(scene.Update(1));
    CHECK(!scene.finder.Result());
}

// 찾는 한 글자로 끝나는 글도 세기, 칠하기, 자리 찾기가 끝난다.
TEST(AssistantFinder_StopsAtTheLastLetter) {
    FinderScene scene;
    REQUIRE(scene.Say(AgentChatEntryKind::User, "banana"));
    REQUIRE(scene.Say(AgentChatEntryKind::User, "a"));
    const SharedPtr<ui::RichText> first = scene.Show("banana");
    const SharedPtr<ui::RichText> second = scene.Show("a");
    REQUIRE(first && second);
    const AssistantSaid::Part firstParts[] = {{"banana", first}};
    const AssistantSaid::Part secondParts[] = {{"a", second}};

    scene.finder.SetText("a");
    REQUIRE(scene.Update(1));
    CHECK(scene.Shows(1, 4));
    CHECK(scene.finder.Step(false) && scene.Shows(4, 4));
    scene.finder.Paint(1, firstParts);
    scene.finder.Paint(2, secondParts);
    CHECK(Painted(*first) == 3 && Painted(*second) == 1);
    CHECK(Selected(*second) == "a");
    static_cast<void>(scene.finder.CurrentBounds(2, secondParts));
    scene.finder.SkipAbove(2, secondParts, 1000.0f);
    CHECK(scene.Shows(4, 4));
}

// 보던 항목이나 그 뒤의 첫 것을 고른다. 없으면 마지막 것이다.
TEST(AssistantFinder_StartsWhereTheUserLooks) {
    FinderScene scene;
    REQUIRE(scene.Say(AgentChatEntryKind::User, "key"));
    REQUIRE(scene.Say(AgentChatEntryKind::Thought, "hm"));
    REQUIRE(scene.Say(AgentChatEntryKind::Answer, "key key"));
    REQUIRE(scene.Say(AgentChatEntryKind::User, "none"));
    scene.finder.SetText("key");
    REQUIRE(scene.Update(2));
    CHECK(scene.Shows(2, 3));

    scene.finder.SetText("ke");
    REQUIRE(scene.Update(4));
    CHECK(scene.Shows(3, 3));
    scene.finder.SetText("k");
    REQUIRE(scene.Update(0));
    CHECK(scene.Shows(3, 3));
}

// 답이 더 와도 고른 것은 그대로다. 고른 것이 없어지면 다시 고른다.
TEST(AssistantFinder_KeepsThePickWhileTextArrives) {
    FinderScene scene;
    REQUIRE(scene.Say(AgentChatEntryKind::User, "red red"));
    REQUIRE(scene.Say(AgentChatEntryKind::Answer, "blue"));
    scene.finder.SetText("red");
    REQUIRE(scene.Update(1) && scene.finder.Step(true) && scene.Shows(2, 2));

    REQUIRE(scene.entries[1].text.TryAssign("blue red"));
    ++scene.entries[1].revision;
    REQUIRE(scene.Update(1));
    CHECK(scene.Shows(2, 3));

    REQUIRE(scene.entries[0].text.TryAssign("none"));
    ++scene.entries[0].revision;
    REQUIRE(scene.Update(1));
    CHECK(scene.Shows(1, 1) && scene.finder.CurrentEntry() == 2);

    // 앞의 항목이 사라졌다.
    REQUIRE(scene.entries.TryRemoveAt(0) && scene.Update(2));
    CHECK(scene.Shows(1, 1) && scene.finder.CurrentEntry() == 2);
}

// 화면에 있는 것을 모두 칠하고 고른 것은 고른 글로 만든다. 사용자가 그 뒤에 고른 글은 풀지 않는다.
TEST(AssistantFinder_PaintsWhatIsShown) {
    FinderScene scene;
    REQUIRE(scene.Say(AgentChatEntryKind::User, "Light and light"));
    REQUIRE(scene.Say(AgentChatEntryKind::User, "a LIGHT"));
    const SharedPtr<ui::RichText> first = scene.Show("Light and light");
    const SharedPtr<ui::RichText> second = scene.Show("a LIGHT");
    REQUIRE(first && second);
    const AssistantSaid::Part firstParts[] = {{"Light and light", first}};
    const AssistantSaid::Part secondParts[] = {{"a LIGHT", second}};
    const auto paint = [&]() noexcept {
        scene.finder.Paint(1, firstParts);
        scene.finder.Paint(2, secondParts);
    };

    scene.finder.SetText("light");
    REQUIRE(scene.Update(1) && scene.finder.Step(true));
    paint();
    CHECK(Painted(*first) == 10 && Painted(*second) == 5);
    CHECK(Selected(*first) == "light" && Selected(*second).IsEmpty());

    REQUIRE(first->Select(0, 1));
    REQUIRE(scene.Update(1));
    paint();
    CHECK(Selected(*first) == "L");

    CHECK(scene.finder.Step(true));
    paint();
    CHECK(Selected(*first).IsEmpty() && Selected(*second) == "LIGHT");

    scene.finder.SetText("");
    paint();
    CHECK(Painted(*first) == 0 && Painted(*second) == 0);
    CHECK(Selected(*first).IsEmpty() && Selected(*second).IsEmpty());
}

// 답의 요소에 보이는 글은 대화의 글에서 센 것과 같은 자리다. 표, 코드, 목록, 칩을 모두 본다.
TEST(AssistantFinder_MatchesTheAnswerOnScreen) {
    constexpr StringView Markdown = "# Cube list\n\n"
                                    "A **cube** and `cube` near [Cube 1](rocks:12), then cube.\n\n"
                                    "- [Cube 2](rocks:13)[Cube 3](rocks:14) cube\n- plain\n\n"
                                    "| Name | Kind |\n|---|---|\n| [Cube 4](rocks:15) | cube |\n\n"
                                    "```json\n{\"cube\": 1}\n```\n\n"
                                    "[docs](https://example.com/cube) end";
    FinderScene scene;
    REQUIRE(scene.Say(AgentChatEntryKind::Answer, Markdown));
    auto answer = scene.scene.parts.Make<AssistantAnswer>(scene.scene.view, uint64{1});
    REQUIRE(answer && answer->Build());
    // 대화 없이 글만 넣는다.
    ui::MarkdownView& view = static_cast<ui::MarkdownView&>(*answer->ChildAt(0));
    REQUIRE(view.SetMarkdown(Text::FromValue(Markdown)));
    Parts parts(scene.scene.allocator);
    REQUIRE(answer->CollectSaid(parts));

    scene.finder.SetText("cube");
    REQUIRE(scene.Update(1));
    REQUIRE(scene.Shows(1, 11));
    scene.finder.Paint(1, parts.View());
    // 화면의 글에서 칩은 한 글자다. 찾은 것마다 그 글이나 칩 하나가 골라진다.
    uint32 chips = 0;
    uint32 words = 0;
    for (uint32 step = 0; step < 11; ++step) {
        for (const AssistantSaid::Part& part : parts) {
            const StringView selected = Selected(*part.shown);
            chips += selected == "\xEF\xBF\xBC" ? 1 : 0;
            words += EqualsIgnoringAsciiCase(selected, "cube") ? 1 : 0;
        }

        CHECK(chips + words == step + 1);
        CHECK(scene.finder.Step(true));
        scene.finder.Paint(1, parts.View());
    }

    CHECK(chips == 4 && words == 7);
}

// 칩의 이름은 뒤에 오는 글과 겹쳐도 끝을 바르게 안다. 이름 안의 어디를 찾아도 그 칩이다.
TEST(AssistantFinder_KnowsWhereEachChipEnds) {
    constexpr StringView Markdown = "see [Main.cpp](/Source/Main.cpp:3). "
                                    "[Directional Light](rocks:12) [Sky Light](rocks:13) sun";
    FinderScene scene;
    REQUIRE(scene.Say(AgentChatEntryKind::Answer, Markdown));
    auto answer = scene.scene.parts.Make<AssistantAnswer>(scene.scene.view, uint64{1});
    REQUIRE(answer && answer->Build());
    ui::MarkdownView& view = static_cast<ui::MarkdownView&>(*answer->ChildAt(0));
    REQUIRE(view.SetMarkdown(Text::FromValue(Markdown)));
    Parts parts(scene.scene.allocator);
    REQUIRE(answer->CollectSaid(parts) && parts.Size() == 1);
    const ui::RichText& shown = *parts[0].shown;
    // 찾는 글과 화면의 글에서 골라져야 하는 자리다.
    const auto picks = [&](StringView wanted, usize begin, usize end) noexcept {
        scene.finder.SetText(wanted);
        usize from = 0;
        usize to = 0;
        if (!scene.Update(1)) {
            return false;
        }

        scene.finder.Paint(1, parts.View());
        shown.GetSelection(from, to);
        return from == begin && to == end;
    };

    // "see C. C C sun"이고 칩(C)은 3 byte다.
    CHECK(picks("cpp", 4, 7));
    CHECK(picks("Main", 4, 7));
    CHECK(picks(". ", 7, 9));
    CHECK(picks("Directional", 9, 12));
    CHECK(picks("Sky", 13, 16));
    CHECK(picks("sun", 17, 20));
    CHECK(picks("light sky", 9, 16));
}

// 같은 항목에서 화면 위로 지나간 것은 건너뛴다.
TEST(AssistantFinder_SkipsWhatIsAboveTheView) {
    FinderScene scene;
    REQUIRE(scene.Say(AgentChatEntryKind::Answer, "key\n\nkey\n\nnone"));
    REQUIRE(scene.Say(AgentChatEntryKind::User, "key"));
    auto stack = scene.scene.parts.Column();
    const SharedPtr<ui::RichText> shown[] = {scene.Show("key"), scene.Show("key"),
                                             scene.Show("none")};
    Parts parts(scene.scene.allocator);
    for (const SharedPtr<ui::RichText>& text : shown) {
        scene.scene.parts.Add(stack, text);
        REQUIRE(text && parts.TryPushBack({text->GetPlainText(), text}));
    }

    REQUIRE(scene.scene.parts.IsGood() && stack->Prepass(1) &&
            stack->Arrange(ui::Geometry::Root({200, 200}, {})));
    const float second = shown[1]->GetGeometry().render.Apply(Vec2{}).y;
    scene.finder.SetText("key");
    REQUIRE(scene.Update(1));
    scene.finder.SkipAbove(1, parts.View(), 0.0f);
    CHECK(scene.Shows(1, 3));
    CHECK(scene.finder.CurrentBounds(1, parts.View()) &&
          !scene.finder.CurrentBounds(2, parts.View()));
    scene.finder.SkipAbove(1, parts.View(), second + 1.0f);
    CHECK(scene.Shows(2, 3));
    scene.finder.SkipAbove(1, parts.View(), 190.0f);
    CHECK(scene.Shows(3, 3) && scene.finder.CurrentEntry() == 2);
}

} // namespace rocks::editor
