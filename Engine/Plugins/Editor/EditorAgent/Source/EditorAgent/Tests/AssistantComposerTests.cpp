#include "../Private/AssistantChips.h"
#include "../Private/AssistantComposer.h"
#include "../Private/AssistantComposerActions.h"
#include "../Private/AssistantComposerBar.h"
#include "../Private/AssistantInput.h"
#include "../Private/AssistantStyle.h"
#include "../Private/AssistantWaitingList.h"
#include "AgentChatScene.h"
#include "AssistantBlockScene.h"

#include <UiCore/Geometry.h>
#include <UiFramework/Application/Application.h>

// 입력 칸의 시험이다(Docs/Design/EditorAgent 1.11.1절): 글과 아래 줄의 자리, 좁을 때 접는 순서.
// 글자의 폭은 5다.

namespace rocks::editor {

namespace assistant_composer_tests_file {

class SilentActions final : public AssistantComposerActions {
public:
    void Submit() noexcept override {
    }

    void StopWork() noexcept override {
    }

    void DraftChanged(StringView) noexcept override {
    }

    void ChooseOption(StringView, StringView) noexcept override {
        ++choices;
    }

    Result<void> FillAttachMenu(ui::MenuBuilder&) noexcept override {
        return Result<void>::Success();
    }

    void RemoveAttachment(usize) noexcept override {
    }

    bool CanPastePicture() const noexcept override {
        return false;
    }

    void PastePicture() noexcept override {
    }

    void EditWaiting(uint64) noexcept override {
    }

    void RemoveWaiting(uint64) noexcept override {
    }

    void SendWaiting() noexcept override {
    }

    void SearchMentions(StringView, Array<AssistantMention>&) noexcept override {
    }

    void AddMention(const AssistantMention&) noexcept override {
    }

    StringView SentMessage(usize) const noexcept override {
        return {};
    }

    bool FocusRequest(uint32) noexcept override {
        return false;
    }

    int32 choices = 0;
};

// 모드·모델·노력 셋을 고를 수 있는 대화다.
struct ComposerScene {
    bool Build() noexcept {
        bar = scene.parts.Make<AssistantComposerBar>(scene.parts, actions);
        return bar && chat.Send("hello") && chat.Ready() && bar->Build() &&
               bar->Refresh(&chat.chat, false);
    }

    bool Arrange(float width) noexcept {
        return bar->Prepass(1) &&
               bar->ArrangeIfNeeded(ui::Geometry::Root({width, AssistantStyle::SendSize}, {}));
    }

    static float Left(const ui::Element& element) noexcept {
        return element.GetGeometry().render.Apply(Vec2{}).x;
    }

    // element 아래에서 그려지는 꺾쇠다. 숨긴 것 안은 보지 않는다.
    static const ui::Element* Chevron(const ui::Element& element) noexcept {
        if (element.GetVisibility() == ui::Visibility::Hidden ||
            element.GetVisibility() == ui::Visibility::Collapsed) {
            return nullptr;
        }

        constexpr Vec2 Size{AssistantStyle::ChevronSize, AssistantStyle::ChevronSize};
        if (element.GetGeometry().size == Size) {
            return &element;
        }

        for (usize at = 0; at < element.ChildCount(); ++at) {
            if (const ui::Element* const found = Chevron(*element.ChildAt(at))) {
                return found;
            }
        }

        return nullptr;
    }

    // 보이는 단추 가운데 index번째다. 마지막은 보내기다.
    const ui::Element* Shown(usize index) const noexcept {
        for (usize at = 0; at < bar->ChildCount(); ++at) {
            const ui::Element* const child = bar->ChildAt(at);
            if (child->GetVisibility() == ui::Visibility::Visible && index-- == 0) {
                return child;
            }
        }

        return nullptr;
    }

    assistant_test::BlockScene scene;
    agent_chat_test::ChatScene chat{false};
    SilentActions actions;
    SharedPtr<AssistantComposerBar> bar;
};

} // namespace assistant_composer_tests_file

using namespace assistant_composer_tests_file;
using assistant_test::ShowsText;

// 이름을 뺀 줄에서 아이콘의 가운데는 상자의 왼쪽 끝에서 27, 62, 116, 170이다(UE 26, 62, 115.5,
// 169).
TEST(AssistantComposerBar_PlacesTheFoldedChoicesAtEvenSteps) {
    ComposerScene scene;
    REQUIRE(scene.Build() && scene.chat.FinishTurn());
    REQUIRE(scene.bar->Refresh(&scene.chat.chat, false) && scene.Arrange(260));
    REQUIRE(scene.Shown(4) != nullptr);
    CHECK(ComposerScene::Left(*scene.Shown(0)) == 0);
    CHECK(ComposerScene::Left(*scene.Shown(1)) == 31);
    CHECK(ComposerScene::Left(*scene.Shown(2)) == 85);
    CHECK(ComposerScene::Left(*scene.Shown(3)) == 139);
    CHECK(scene.Shown(1)->GetGeometry().size == Vec2(50, 28));
    CHECK(ComposerScene::Left(*scene.Shown(4)) == 260 - AssistantStyle::SendSize);
}

// 넓으면 이름을 보이고, 좁으면 오른쪽 것부터 ⋯ 메뉴로 옮긴다. 일하는 중이라 멈추기도 보이지만
// 어느 폭에서도 서로 겹치지 않는다. 126은 붙이기·⋯·멈추기·보내기가 들어가는 가장 좁은 폭이다.
TEST(AssistantComposerBar_FoldsFromTheRightWhenNarrow) {
    ComposerScene scene;
    REQUIRE(scene.Build() && scene.Arrange(700));
    REQUIRE(scene.Shown(3) != nullptr);
    CHECK(scene.Shown(1)->GetGeometry().size.x > 50);

    for (float width = 126; width < 300; width += 7) {
        REQUIRE(scene.Arrange(width));
        float right = 0;
        usize count = 0;
        while (const ui::Element* const shown = scene.Shown(count)) {
            CHECK(ComposerScene::Left(*shown) >= right);
            right = ComposerScene::Left(*shown) + shown->GetGeometry().size.x;
            ++count;
        }

        CHECK(count >= 4 && right <= width);
    }
}

// 이름을 뺀 단추에서도 꺾쇠는 단추 안에 있다. 숨긴 이름이 폭을 차지하면 꺾쇠가 옆 단추의 아이콘에
// 겹친다.
TEST(AssistantComposerBar_KeepsTheChevronInsideTheFoldedChoice) {
    ComposerScene scene;
    REQUIRE(scene.Build() && scene.chat.FinishTurn());
    REQUIRE(scene.bar->Refresh(&scene.chat.chat, false));
    const float widths[] = {700.0f, 260.0f};
    for (const float width : widths) {
        REQUIRE(scene.Arrange(width) && scene.Shown(4) != nullptr);
        for (usize index = 1; index <= 3; ++index) {
            const ui::Element& choice = *scene.Shown(index);
            const ui::Element* const chevron = ComposerScene::Chevron(choice);
            REQUIRE(chevron != nullptr);
            CHECK(ComposerScene::Left(*chevron) + AssistantStyle::ChevronSize <=
                  ComposerScene::Left(choice) + choice.GetGeometry().size.x);
        }
    }
}

// 폭이 바뀌어 다시 보이는 단추와 이름은 그 배치 한 번에 제 크기를 갖는다. 다음 갱신을 기다리지
// 않는다.
TEST(AssistantComposerBar_ShowsWhatItUnfoldsInTheSameLayout) {
    ComposerScene scene;
    REQUIRE(scene.Build() && scene.chat.FinishTurn());
    REQUIRE(scene.bar->Refresh(&scene.chat.chat, false) && scene.Arrange(152));
    // 붙이기, 선택 하나, ⋯, 보내기다.
    REQUIRE(scene.Shown(3) != nullptr && scene.Shown(4) == nullptr);
    CHECK(scene.Shown(2)->GetDesiredSize().x > 0 && scene.Shown(2)->GetGeometry().size.x == 28);

    REQUIRE(scene.Arrange(700));
    for (usize index = 1; index <= 3; ++index) {
        const ui::Element* const choice = scene.Shown(index);
        REQUIRE(choice != nullptr);
        // 이름까지 보인 단추는 제 내용보다 좁지 않다.
        CHECK(choice->GetDesiredSize().x > 50 &&
              choice->GetGeometry().size.x >= choice->GetDesiredSize().x);
    }
}

// 대화를 바꾸면 앞 대화를 잊은 뒤 같은 프레임에 새 대화를 보인다. 빈 줄이 한 프레임도 보이지
// 않는다.
TEST(AssistantComposer_KeepsTheBarWhileTheChatChanges) {
    ComposerScene scene;
    REQUIRE(scene.Build());
    auto composer = scene.scene.parts.Make<AssistantComposer>(scene.scene.parts, scene.actions);
    REQUIRE(composer && composer->Build());
    const AssistantComposer::Shown shown{.chat = &scene.chat.chat, .selection = {}, .open = true};
    ui::Application app{scene.scene.allocator};
    app.SetRoot(composer);
    const auto draw = [&]() noexcept {
        REQUIRE(app.UpdatePaintCache(ui::Geometry::Root({400, 96}, {}), 1));
    };
    REQUIRE(composer->Refresh(shown));
    draw();
    draw();
    const ui::Element* bar = nullptr;
    const ui::Element* const column = composer->ChildAt(0);
    for (usize index = 0; index < column->ChildCount(); ++index) {
        bar = column->ChildAt(index)->IsA<AssistantComposerBar>() ? column->ChildAt(index) : bar;
    }

    REQUIRE(bar != nullptr);
    const auto count = [bar]() noexcept {
        usize shownCount = 0;
        for (usize index = 0; index < bar->ChildCount(); ++index) {
            const ui::Element& child = *bar->ChildAt(index);
            shownCount += child.GetVisibility() == ui::Visibility::Visible &&
                                  child.GetGeometry().size.x > 0 && child.GetDesiredSize().x > 0
                              ? 1
                              : 0;
        }

        return shownCount;
    };
    const usize before = count();
    CHECK(before >= 5);
    composer->ForgetChat();
    CHECK(count() == before);
    draw();
    CHECK(count() == before);
    REQUIRE(composer->Refresh(shown));
    draw();
    CHECK(count() == before);
    app.SetRoot({});
}

// 글의 왼쪽 끝은 상자의 끝에서 20이고 오른쪽도 20이다. 빈 칸의 높이는 정한 값이다.
TEST(AssistantComposer_AlignsTheTextWithTheFirstIcon) {
    ComposerScene scene;
    REQUIRE(scene.Build());
    auto composer = scene.scene.parts.Make<AssistantComposer>(scene.scene.parts, scene.actions);
    REQUIRE(composer && composer->Build());
    REQUIRE(composer->Refresh({.chat = &scene.chat.chat, .selection = {}, .open = true}));
    REQUIRE(composer->Prepass(1));
    const float height = composer->MeasureForWidth(400).y;
    REQUIRE(composer->ArrangeIfNeeded(ui::Geometry::Root({400, height}, {})));
    const ui::Element* input = nullptr;
    const ui::Element* bar = nullptr;
    const ui::Element* const column = composer->ChildAt(0);
    for (usize index = 0; index < column->ChildCount(); ++index) {
        const ui::Element* const child = column->ChildAt(index);
        input = child->IsA<AssistantInput>() ? child : input;
        bar = child->IsA<AssistantComposerBar>() ? child : bar;
    }

    REQUIRE(input != nullptr && bar != nullptr);
    CHECK(ComposerScene::Left(*input) == 20 && input->GetGeometry().size.x == 360);
    CHECK(ComposerScene::Left(*bar) == 20 - AssistantComposerBar::TextInset);
    CHECK(ComposerScene::Left(*bar) + bar->GetGeometry().size.x == 388);
}

// 창은 배치할 때마다 입력 칸의 높이를 다시 정한다. 바뀐 것이 없는데 배치를 다시 요청하면 가만히 둔
// 창도 끝없이 다시 그려진다.
TEST(AssistantComposer_RestsWhenNothingChanges) {
    ComposerScene scene;
    REQUIRE(scene.Build());
    auto composer = scene.scene.parts.Make<AssistantComposer>(scene.scene.parts, scene.actions);
    REQUIRE(composer && composer->Build());
    REQUIRE(composer->Refresh({.chat = &scene.chat.chat, .selection = {}, .open = true}));
    float height = 0;
    const auto layOut = [&](float panelHeight, bool hasFloats) noexcept {
        for (uint32 frame = 0; frame < 3; ++frame) {
            REQUIRE(composer->Prepass(1));
            height = composer->FitHeight(400, panelHeight, hasFloats);
            REQUIRE(composer->ArrangeIfNeeded(ui::Geometry::Root({400, height}, {})));
        }

        CHECK(!composer->IsLayoutPending());
        CHECK(composer->FitHeight(400, panelHeight, hasFloats) == height);
        CHECK(!composer->IsLayoutPending());
    };
    layOut(1000, false);
    layOut(200, true);

    // 한 줄에 72글자다. 긴 글은 높은 창에서 정한 줄까지, 뜬 것이 있는 낮은 창에서 한 줄까지만
    // 커진다.
    REQUIRE(composer->Input().SetText("a"));
    layOut(1000, false);
    const float oneLine = height;
    const float line = composer->Input().LineHeight();
    char letters[72 * 12];
    for (char& letter : letters) {
        letter = 'a';
    }

    REQUIRE(composer->Input().SetText(StringView(letters, sizeof(letters))));
    layOut(1000, false);
    CHECK(height == oneLine + line * static_cast<float>(AssistantStyle::ComposerLines - 1));
    layOut(200, true);
    CHECK(height == oneLine);
    layOut(1000, false);
    CHECK(height == oneLine + line * static_cast<float>(AssistantStyle::ComposerLines - 1));
}

// 고른 것과 붙인 것은 한 줄에 이어진다. ×의 순서도 이어진 순서다.
TEST(AssistantComposer_ShowsTheSelectionAndTheAttachmentsInOneLine) {
    ComposerScene scene;
    REQUIRE(scene.Build());
    const auto add = [&](Array<AgentChatAttachment>& out, StringView name) noexcept {
        AgentChatAttachment made(scene.scene.allocator);
        CHECK(made.name.TryAssign(name) && out.TryPushBack(Move(made)));
    };
    Array<AgentChatAttachment> selection(scene.scene.allocator);
    add(selection, "Ball");
    add(scene.chat.chat.Draft().attachments, "Crate");
    auto composer = scene.scene.parts.Make<AssistantComposer>(scene.scene.parts, scene.actions);
    REQUIRE(composer && composer->Build());
    REQUIRE(
        composer->Refresh({.chat = &scene.chat.chat, .selection = selection.View(), .open = true}));
    REQUIRE(composer->Prepass(1));
    const float height = composer->MeasureForWidth(400).y;
    REQUIRE(composer->ArrangeIfNeeded(ui::Geometry::Root({400, height}, {})));
    const ui::Element* const column = composer->ChildAt(0);
    const ui::Element* chips = nullptr;
    for (usize index = 0; index < column->ChildCount(); ++index) {
        chips = column->ChildAt(index)->IsA<AssistantChips>() ? column->ChildAt(index) : chips;
    }

    REQUIRE(chips != nullptr && chips->ChildAt(0)->ChildCount() == 2);
    const ui::Element& ball = *chips->ChildAt(0)->ChildAt(0);
    const ui::Element& crate = *chips->ChildAt(0)->ChildAt(1);
    CHECK(ball.GetGeometry().render.Apply(Vec2{}).y == crate.GetGeometry().render.Apply(Vec2{}).y);
    CHECK(ComposerScene::Left(crate) == ComposerScene::Left(ball) + ball.GetGeometry().size.x + 5);
}

// 기다리는 말의 목록은 언제 가는지를 말한다: 이 차례가 끝나면, 다른 대화가 끝나면(이 대화는 쉬는데
// 자리가 없음), 멈췄으므로 사용자가 보낼 때. 단추는 마지막 것에만 있다.
TEST(AssistantWaitingList_TellsWhenItIsSent) {
    ComposerScene scene;
    REQUIRE(scene.Build());
    auto list = scene.scene.parts.Make<AssistantWaitingList>(scene.scene.parts, scene.actions);
    REQUIRE(list && list->Build() && list->Refresh(&scene.chat.chat, false));
    CHECK(list->GetVisibility() == ui::Visibility::Collapsed);

    REQUIRE(scene.chat.chat.Enqueue("later", Array<AgentChatAttachment>(scene.scene.allocator)));
    REQUIRE(list->Refresh(&scene.chat.chat, false));
    CHECK(list->GetVisibility() == ui::Visibility::Visible);
    CHECK(ShowsText(*list, "later") && ShowsText(*list, "Sent when the agent is done"));
    CHECK(!ShowsText(*list, "Send now"));

    REQUIRE(scene.chat.FinishTurn() && !scene.chat.chat.IsWorking());
    REQUIRE(list->Refresh(&scene.chat.chat, false));
    CHECK(ShowsText(*list, "Sent when another chat is done") && !ShowsText(*list, "Send now"));

    REQUIRE(list->Refresh(&scene.chat.chat, true));
    CHECK(ShowsText(*list, "Not sent because the agent stopped"));
    CHECK(ShowsText(*list, "Send now"));
}

} // namespace rocks::editor
