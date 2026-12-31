#include "../Private/AssistantComposer.h"
#include "../Private/AssistantComposerActions.h"
#include "../Private/AssistantComposerBar.h"
#include "../Private/AssistantInput.h"
#include "../Private/AssistantStyle.h"
#include "AgentChatScene.h"
#include "AssistantBlockScene.h"

#include <UiCore/Geometry.h>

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

    // 보이는 단추 가운데 index번째다. 마지막은 보내기다.
    const ui::Element* Shown(usize index) const noexcept {
        for (usize at = 0; at < bar->ChildCount(); ++at) {
            const ui::Element* const child = bar->ChildAt(at);
            if (child->GetVisibility() != ui::Visibility::Collapsed && index-- == 0) {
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

} // namespace rocks::editor
