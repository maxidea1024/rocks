#include "../Private/AgentChatProgram.h"
#include "../Private/AssistantActionsCard.h"
#include "../Private/AssistantDiffView.h"
#include "../Private/AssistantNoticeCard.h"
#include "../Private/AssistantRequestCard.h"
#include "../Private/AssistantStyle.h"
#include "AgentChatScene.h"
#include "AssistantBlockScene.h"

#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <UiCore/Geometry.h>
#include <UiFramework/Controls/Button.h>

// 대화의 카드들의 시험이다(Docs/Design/EditorAgent 1.1절의 치수).

namespace rocks::editor {

namespace assistant_card_tests_file {

constexpr float Width = 420;

const ui::TextLabel* FindLabel(const ui::Element& root, StringView text) noexcept {
    if (root.GetVisibility() == ui::Visibility::Collapsed) {
        return nullptr;
    }

    if (const auto* const label = ui::ElementCast<ui::TextLabel>(&root);
        label != nullptr && label->GetText() == text) {
        return label;
    }

    for (usize index = 0; index < root.ChildCount(); ++index) {
        if (const ui::TextLabel* const found = FindLabel(*root.ChildAt(index), text)) {
            return found;
        }
    }

    return nullptr;
}

// text가 든 단추다.
const ui::Button* FindButton(const ui::Element& root, StringView text) noexcept {
    if (const auto* const button = ui::ElementCast<ui::Button>(&root);
        button != nullptr && FindLabel(root, text) != nullptr) {
        return button;
    }

    for (usize index = 0; index < root.ChildCount(); ++index) {
        if (const ui::Button* const found = FindButton(*root.ChildAt(index), text)) {
            return found;
        }
    }

    return nullptr;
}

Vec2 Place(const ui::Element& element) noexcept {
    return element.GetGeometry().render.Apply(Vec2{});
}

bool IsNear(float left, float right) noexcept {
    return math::Abs(left - right) < 0.6f;
}

struct CardScene {
    // 도구 하나를 쓰고 끝낸다. 실패하면 output이 까닭이다.
    bool Use(StringView id, StringView command, bool fails, StringView output) noexcept {
        StringBuilder<512> used(chat.allocator);
        used.Append(R"({"type":"assistant","message":{"content":[{"type":"tool_use","id":")")
            .Append(id)
            .Append(R"(","name":"Bash","input":{"command":")")
            .Append(command)
            .Append(R"("}}]}})");
        StringBuilder<512> done(chat.allocator);
        done.Append(R"({"type":"user","message":{"content":[{"type":"tool_result",)")
            .Append(R"("tool_use_id":")")
            .Append(id)
            .Append(fails ? R"(","is_error":true,"content":")" : R"(","content":")")
            .Append(output)
            .Append(R"("}]}})");
        return chat.Hear(used.View()) && chat.Hear(done.View());
    }

    uint64 FirstTool() const noexcept {
        for (const AgentChatEntry& entry : chat.chat.Entries()) {
            if (entry.tool) {
                return entry.number;
            }
        }

        return 0;
    }

    // 폭에 맞춘 높이로 놓고 그 높이를 돌려준다.
    static float Arrange(ui::Element& element, float width) noexcept {
        CHECK(element.Prepass(1));
        const float height = element.MeasureForWidth(width).y;
        CHECK(element.Prepass(1));
        CHECK(element.ArrangeIfNeeded(ui::Geometry::Root({width, height}, {})));
        return height;
    }

    assistant_test::BlockScene scene;
    agent_chat_test::ChatScene chat{false};
};

} // namespace assistant_card_tests_file

using namespace assistant_card_tests_file;

// 머리의 글은 왼쪽 끝에서 40, 줄의 글은 62다. 머리는 44, 한 줄짜리 줄은 37이다.
TEST(AssistantActionsCard_IndentsTheRowsUnderTheHead) {
    CardScene bench;
    REQUIRE(bench.chat.Send("go") && bench.chat.Ready());
    REQUIRE(bench.Use("a", "ls", false, "ok") && bench.Use("b", "rm x", true, "no such file"));
    REQUIRE(bench.chat.FinishTurn());
    const uint64 first = bench.FirstTool();
    auto card = bench.scene.parts.Make<AssistantActionsCard>(bench.scene.view, first);
    REQUIRE(card && card->Build() && card->Refresh(bench.chat.chat));
    const float closed = CardScene::Arrange(*card, Width);
    CHECK(IsNear(closed, AssistantStyle::CardHeadHeight + 2));

    bench.chat.chat.SetCardFold(first, AgentChatFold::Open);
    REQUIRE(card->Refresh(bench.chat.chat));
    const float open = CardScene::Arrange(*card, Width);
    const ui::TextLabel* const head = FindLabel(*card, "2 actions, 1 failed");
    const ui::TextLabel* const row = FindLabel(*card, "Run ls");
    const ui::TextLabel* const failed = FindLabel(*card, "Run rm x");
    const ui::TextLabel* const why = FindLabel(*card, "no such file");
    REQUIRE(head != nullptr && row != nullptr && failed != nullptr && why != nullptr);
    CHECK(IsNear(Place(*head).x, 40));
    CHECK(IsNear(Place(*row).x, 62));
    CHECK(IsNear(Place(*why).x, Place(*failed).x));
    CHECK(IsNear(Place(*failed).y - Place(*row).y, AssistantStyle::CardRowHeight));
    CHECK(open > closed + AssistantStyle::CardRowHeight * 2);
}

// 이름은 두 줄까지 보이고 넘으면 줄인다.
TEST(AssistantToolRow_ShowsTwoLinesOfALongName) {
    CardScene bench;
    REQUIRE(bench.chat.Send("go") && bench.chat.Ready());
    StringBuilder<256> command(bench.chat.allocator);
    for (uint32 index = 0; index < 40; ++index) {
        command.Append("word ");
    }

    REQUIRE(bench.Use("a", "ls", false, "ok") && bench.Use("b", command.View(), false, "ok"));
    REQUIRE(bench.chat.FinishTurn());
    const uint64 first = bench.FirstTool();
    bench.chat.chat.SetCardFold(first, AgentChatFold::Open);
    auto card = bench.scene.parts.Make<AssistantActionsCard>(bench.scene.view, first);
    REQUIRE(card && card->Build() && card->Refresh(bench.chat.chat));
    const float height = CardScene::Arrange(*card, Width);
    // 시험 글꼴의 한 줄은 10 * 1.43이다. 두 줄에 위아래 여백 6씩이다.
    const float line = 10 * AssistantStyle::LineHeight;
    const float expected =
        AssistantStyle::CardHeadHeight + 2 + AssistantStyle::CardRowHeight + line * 2 + 12;
    CHECK(math::Abs(height - expected) < 1.5f);
}

// 하나뿐인 도구는 접힌 머리에 하는 일을 적고, 펼치면 줄이 말하므로 되풀이하지 않는다.
TEST(AssistantActionsCard_NamesTheOnlyActionWhenClosed) {
    CardScene bench;
    REQUIRE(bench.chat.Send("go") && bench.chat.Ready());
    REQUIRE(bench.Use("a", "ls", false, "ok") && bench.chat.FinishTurn());
    const uint64 first = bench.FirstTool();
    auto card = bench.scene.parts.Make<AssistantActionsCard>(bench.scene.view, first);
    REQUIRE(card && card->Build() && card->Refresh(bench.chat.chat));
    CardScene::Arrange(*card, Width);
    CHECK(FindLabel(*card, "Run ls") != nullptr && FindLabel(*card, "1 action") == nullptr);
    bench.chat.chat.SetCardFold(first, AgentChatFold::Open);
    REQUIRE(card->Refresh(bench.chat.chat));
    CHECK(FindLabel(*card, "Run ls") != nullptr && FindLabel(*card, "1 action") != nullptr);
}

// 프로젝트의 파일은 그 폴더에서 시작하는 경로로 보인다. 밖의 파일은 전체 경로다.
TEST(AssistantDiffView_ShowsThePathInTheProject) {
    CardScene bench;
    AgentChatFileChange change(bench.chat.allocator);
    REQUIRE(change.path.TryAssign("c:\\game\\Scripts\\Door.spark"));
    REQUIRE(change.before.TryAssign("a\nb\n") && change.after.TryAssign("a\nc\nd\n"));
    auto diff = bench.scene.parts.Make<AssistantDiffView>(bench.scene.view);
    REQUIRE(diff && diff->Build(change));
    CardScene::Arrange(*diff, Width);
    CHECK(FindLabel(*diff, "Scripts/Door.spark") != nullptr);
    CHECK(FindLabel(*diff, "+2") != nullptr && FindLabel(*diff, "−1") != nullptr);

    REQUIRE(change.path.TryAssign("D:\\Other\\Door.spark"));
    auto outside = bench.scene.parts.Make<AssistantDiffView>(bench.scene.view);
    REQUIRE(outside && outside->Build(change));
    CHECK(FindLabel(*outside, "D:/Other/Door.spark") != nullptr);
}

// 경로가 길어도 줄 수는 카드 안에 남는다.
TEST(AssistantDiffView_KeepsTheCountsInside) {
    CardScene bench;
    AgentChatFileChange change(bench.chat.allocator);
    REQUIRE(change.path.TryAssign("C:/Game/A/Very/Long/Folder/Name/For/A/Script/That/Is/Deep.txt"));
    REQUIRE(change.before.TryAssign("a\n") && change.after.TryAssign("b\n"));
    auto diff = bench.scene.parts.Make<AssistantDiffView>(bench.scene.view);
    REQUIRE(diff && diff->Build(change));
    constexpr float Narrow = 160;
    CardScene::Arrange(*diff, Narrow);
    const ui::TextLabel* const removed = FindLabel(*diff, "−1");
    REQUIRE(removed != nullptr);
    CHECK(Place(*removed).x + removed->GetGeometry().size.x <= Narrow + 0.5f);
}

// 바꿀 파일을 보이면 그 이름을 제목으로 되풀이하지 않는다.
TEST(AssistantRequestCard_NamesTheFileOnce) {
    CardScene bench;
    REQUIRE(bench.chat.Send("go") && bench.chat.Ready());
    REQUIRE(bench.chat.Hear(
        R"({"type":"control_request","request_id":"q1","request":{"subtype":"can_use_tool",)"
        R"("tool_name":"Edit","input":{"file_path":"C:/Game/Scripts/Door.spark",)"
        R"("old_string":"a","new_string":"b"}}})"));
    REQUIRE(bench.chat.chat.Requests().Size() == 1);
    const AgentChatRequest& request = bench.chat.chat.Requests()[0];
    auto card = bench.scene.parts.Make<AssistantRequestCard>(bench.scene.view, request.number);
    REQUIRE(card && card->Build() && card->Refresh(bench.chat.chat));
    CHECK(FindLabel(*card, "Scripts/Door.spark") != nullptr);
    CHECK(request.title.IsEmpty() || FindLabel(*card, request.title.View()) == nullptr);
}

// Reconnect는 잇는 동안과 이어진 뒤에 꺼지고 그 상태를 말한다. 강조하는 단추는 이것 하나다.
TEST(AssistantNoticeCard_TellsTheConnection) {
    CardScene bench;
    REQUIRE(bench.chat.Send("go") && bench.chat.Ready() && bench.chat.FinishTurn());
    bench.chat.chat.Report(AgentChatFault::NoEditor, {});
    auto card =
        bench.scene.parts.Make<AssistantNoticeCard>(bench.scene.view, bench.chat.Last().number);
    REQUIRE(card && card->Build() && card->Refresh(bench.chat.chat));
    const ui::Button* const again = FindButton(*card, "Reconnect");
    REQUIRE(again != nullptr);
    CHECK(again->IsEnabled());
    const ui::Button* const retry = FindButton(*card, "Try Again");
    CHECK(retry == nullptr || retry->GetStyle().normal != again->GetStyle().normal);

    bench.scene.actions.link = AgentChatEditorLink::Connecting;
    REQUIRE(card->Refresh(bench.chat.chat));
    CHECK(FindButton(*card, "Connecting…") == again && !again->IsEnabled());
    bench.scene.actions.link = AgentChatEditorLink::Connected;
    REQUIRE(card->Refresh(bench.chat.chat));
    CHECK(FindButton(*card, "Connected") == again && !again->IsEnabled());
    bench.scene.actions.link = AgentChatEditorLink::None;
    REQUIRE(card->Refresh(bench.chat.chat));
    CHECK(FindButton(*card, "Reconnect") == again && again->IsEnabled());
}

} // namespace rocks::editor
