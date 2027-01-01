#include "../Private/AgentChatProgram.h"
#include "../Private/AgentPicture.h"
#include "../Private/AssistantActionsCard.h"
#include "../Private/AssistantBubble.h"
#include "../Private/AssistantDiffView.h"
#include "../Private/AssistantNoticeCard.h"
#include "../Private/AssistantPictureButton.h"
#include "../Private/AssistantPlanCard.h"
#include "../Private/AssistantRequestCard.h"
#include "../Private/AssistantStyle.h"
#include "AgentChatScene.h"
#include "AssistantBlockScene.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <RasterCodec/RasterDecode.h>
#include <UiCore/Geometry.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>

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

const AssistantPictureButton* FindPicture(const ui::Element& root) noexcept {
    if (const auto* const picture = ui::ElementCast<AssistantPictureButton>(&root)) {
        return picture;
    }

    for (usize index = 0; index < root.ChildCount(); ++index) {
        if (const AssistantPictureButton* const found = FindPicture(*root.ChildAt(index))) {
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

// 하나뿐인 도구의 카드를 펼치면 그 자세한 내용까지 한 번에 나온다. 여럿이면 줄만 나온다.
TEST(AssistantActionsCard_OpensTheOnlyActionAtOnce) {
    for (const bool alone : {true, false}) {
        CardScene bench;
        REQUIRE(bench.chat.Send("go") && bench.chat.Ready());
        REQUIRE(bench.Use("a", "ls", false, "ok"));
        REQUIRE(alone || bench.Use("b", "pwd", false, "ok"));
        REQUIRE(bench.chat.FinishTurn());
        auto card =
            bench.scene.parts.Make<AssistantActionsCard>(bench.scene.view, bench.FirstTool());
        REQUIRE(card && card->Build() && card->Refresh(bench.chat.chat));
        CardScene::Arrange(*card, Width);
        const ui::TextLabel* const head = FindLabel(*card, alone ? "Run ls" : "2 actions");
        REQUIRE(head != nullptr);
        ui::Application app(bench.chat.allocator);
        app.SetRoot(card);
        const Vec2 at = Place(*head) + Vec2{4, 4};
        REQUIRE(app.RoutePointer({ui::PointerEventType::Down, at, 1}));
        REQUIRE(app.RoutePointer({ui::PointerEventType::Up, at, 1}));
        CHECK(bench.scene.actions.cardFold == AgentChatFold::Open);
        CHECK(bench.scene.actions.rowFold == (alone ? AgentChatFold::Open : AgentChatFold::Auto));
        app.SetRoot({});
    }
}

// 도구가 찍은 그림은 제 크기로 보이고 카드가 그만큼 높다. 좁으면 비율을 지키며 줄어든다.
TEST(AssistantActionsCard_ShowsThePicture) {
    CardScene bench;
    REQUIRE(bench.chat.Send("go") && bench.chat.Ready());
    REQUIRE(bench.Use("a", "ls", false, "ok") && bench.chat.FinishTurn());
    const uint64 first = bench.FirstTool();
    auto card = bench.scene.parts.Make<AssistantActionsCard>(bench.scene.view, first);
    REQUIRE(card && card->Build());
    bench.chat.chat.SetCardFold(first, AgentChatFold::Open);
    REQUIRE(card->Refresh(bench.chat.chat));
    const float before = CardScene::Arrange(*card, Width);

    raster::RasterImage image(bench.chat.allocator);
    image.format = raster::PixelFormat::RGBA8;
    image.width = 520;
    image.height = 260;
    REQUIRE(image.pixels.TryResize(usize{520} * 260 * 4));
    Array<uint8> png(bench.chat.allocator);
    REQUIRE(WriteAgentPicture(bench.chat.allocator, image, AgentPictureMaxSide, png));
    bench.chat.chat.AddToolPicture("a", png.View());
    REQUIRE(card->Refresh(bench.chat.chat));
    const float wide = CardScene::Arrange(*card, Width);
    const AssistantPictureButton* const picture = FindPicture(*card);
    REQUIRE(picture != nullptr);
    const Vec2 shown = picture->GetGeometry().size;
    CHECK(IsNear(shown.x, 260) && IsNear(shown.y, 130));
    CHECK(wide > before + 130);
    CHECK(Place(*picture).y + shown.y <= wide);

    CardScene::Arrange(*card, 220);
    const float narrow = CardScene::Arrange(*card, 220);
    const Vec2 small = picture->GetGeometry().size;
    CHECK(small.x > 100 && Place(*picture).x + small.x <= 220);
    CHECK(math::Abs(small.y - small.x * 0.5f) < 1.5f);
    CHECK(narrow < wide);
}

// 도구 하나가 끝나고 다음 것이 오기 전에도 펼친 채다. 차례가 끝나면 접힌다.
TEST(AssistantActionsCard_StaysOpenBetweenTools) {
    CardScene bench;
    REQUIRE(bench.chat.Send("go") && bench.chat.Ready());
    REQUIRE(bench.Use("a", "ls", false, "ok"));
    auto card = bench.scene.parts.Make<AssistantActionsCard>(bench.scene.view, bench.FirstTool());
    REQUIRE(card && card->Build() && card->Refresh(bench.chat.chat));
    CHECK(FindLabel(*card, "1 action") != nullptr && FindLabel(*card, "Run ls") != nullptr);
    REQUIRE(bench.Use("b", "pwd", false, "ok") && card->Refresh(bench.chat.chat));
    CHECK(FindLabel(*card, "2 actions") != nullptr && FindLabel(*card, "Run pwd") != nullptr);
    REQUIRE(bench.chat.FinishTurn() && card->Refresh(bench.chat.chat));
    CHECK(FindLabel(*card, "2 actions") != nullptr && FindLabel(*card, "Run pwd") == nullptr);
}

// 줄을 펼쳐 읽던 카드는 차례가 끝나도 접히지 않는다.
TEST(AssistantActionsCard_StaysOpenWhileARowIsRead) {
    CardScene bench;
    REQUIRE(bench.chat.Send("go") && bench.chat.Ready());
    REQUIRE(bench.Use("a", "ls", false, "ok") && bench.Use("b", "pwd", false, "ok"));
    const uint64 first = bench.FirstTool();
    auto card = bench.scene.parts.Make<AssistantActionsCard>(bench.scene.view, first);
    REQUIRE(card && card->Build());
    bench.chat.chat.SetFold(first + 1, AgentChatFold::Open);
    REQUIRE(bench.chat.FinishTurn() && card->Refresh(bench.chat.chat));
    CHECK(FindLabel(*card, "Run pwd") != nullptr);
}

// 도구가 많으면 최근 것만 보이고, 앞의 것은 누르면 나온다.
TEST(AssistantActionsCard_ShowsTheLatestOfMany) {
    CardScene bench;
    REQUIRE(bench.chat.Send("go") && bench.chat.Ready());
    REQUIRE(bench.Use("t0", "cmd0", false, "ok"));
    const uint64 first = bench.FirstTool();
    auto card = bench.scene.parts.Make<AssistantActionsCard>(bench.scene.view, first);
    REQUIRE(card && card->Build());
    for (usize index = 1; index < 30; ++index) {
        StringBuilder<16> id(bench.chat.allocator);
        StringBuilder<16> command(bench.chat.allocator);
        id.AppendFormat("t{}", index);
        command.AppendFormat("cmd{}", index);
        REQUIRE(bench.Use(id.View(), command.View(), false, "ok"));
        REQUIRE(card->Refresh(bench.chat.chat));
    }

    CHECK(FindLabel(*card, "30 actions") != nullptr);
    CHECK(FindLabel(*card, "Run cmd29") != nullptr && FindLabel(*card, "Run cmd18") != nullptr);
    CHECK(FindLabel(*card, "Run cmd17") == nullptr);
    const float some = CardScene::Arrange(*card, Width);
    CHECK(IsNear(some, AssistantStyle::CardHeadHeight + AssistantStyle::CardRowHeight * 13 + 2));
    const ui::TextLabel* const more = FindLabel(*card, "Show 18 earlier actions");
    const ui::TextLabel* const row = FindLabel(*card, "Run cmd20");
    REQUIRE(more != nullptr && row != nullptr);
    CHECK(IsNear(Place(*more).x, Place(*row).x));

    ui::Application app(bench.chat.allocator);
    app.SetRoot(card);
    const Vec2 at = Place(*more) + Vec2{4, 4};
    REQUIRE(app.RoutePointer({ui::PointerEventType::Down, at, 1}));
    REQUIRE(app.RoutePointer({ui::PointerEventType::Up, at, 1}));
    REQUIRE(card->Refresh(bench.chat.chat));
    CHECK(FindLabel(*card, "Run cmd0") != nullptr && FindLabel(*card, "Run cmd29") != nullptr);
    CHECK(FindLabel(*card, "Show 18 earlier actions") == nullptr);
    const float all = CardScene::Arrange(*card, Width);
    CHECK(IsNear(all, AssistantStyle::CardHeadHeight + AssistantStyle::CardRowHeight * 30 + 2));
    const ui::TextLabel* const top = FindLabel(*card, "Run cmd0");
    const ui::TextLabel* const next = FindLabel(*card, "Run cmd1");
    REQUIRE(top != nullptr && next != nullptr);
    CHECK(IsNear(Place(*next).y - Place(*top).y, AssistantStyle::CardRowHeight));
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

// 말에 붙인 것들은 말풍선 안에서 옆으로 이어지고, 모자랄 때만 줄을 바꾼다.
TEST(AssistantBubble_PutsTheAttachmentsSideBySide) {
    CardScene bench;
    Array<AgentChatAttachment> attached(bench.chat.allocator);
    for (const StringView name : {StringView("Crate"), StringView("Ball")}) {
        AgentChatAttachment made(bench.chat.allocator);
        REQUIRE(made.name.TryAssign(name) && attached.TryPushBack(Move(made)));
    }

    REQUIRE(bench.chat.chat.Send("hello", Move(attached)));
    auto bubble = bench.scene.parts.Make<AssistantBubble>(bench.scene.view,
                                                          bench.chat.chat.Entries()[0].number);
    REQUIRE(bubble && bubble->Build() && bubble->Refresh(bench.chat.chat));
    CardScene::Arrange(*bubble, Width);
    const ui::TextLabel* const crate = FindLabel(*bubble, "Crate");
    const ui::TextLabel* const ball = FindLabel(*bubble, "Ball");
    REQUIRE(crate != nullptr && ball != nullptr);
    CHECK(Place(*crate).y == Place(*ball).y && Place(*ball).x > Place(*crate).x);
    constexpr float Narrow = 130;
    CardScene::Arrange(*bubble, Narrow);
    CHECK(Place(*crate).y < Place(*ball).y);
}

// 계획은 대화에 답으로 남으므로 카드에는 제목과 단추만 있다.
TEST(AssistantRequestCard_DoesNotRepeatThePlan) {
    CardScene bench;
    REQUIRE(bench.chat.Send("go") && bench.chat.Ready());
    REQUIRE(bench.chat.Hear(
        R"({"type":"control_request","request_id":"q1","request":{"subtype":"can_use_tool",)"
        R"("tool_name":"ExitPlanMode","input":{"plan":"Build the walls"}}})"));
    REQUIRE(bench.chat.chat.Requests().Size() == 1);
    CHECK(bench.chat.Last().text.View() == "Build the walls");
    auto card = bench.scene.parts.Make<AssistantRequestCard>(bench.scene.view,
                                                             bench.chat.chat.Requests()[0].number);
    REQUIRE(card && card->Build() && card->Refresh(bench.chat.chat));
    CHECK(FindLabel(*card, "Claude Code made a plan") != nullptr);
    CHECK(FindLabel(*card, "Build the walls") == nullptr);
    CHECK(card->FirstButton());
}

// 창에 놓인 허락 카드다. 명령이 길어 다 보이려면 창보다 높아야 한다.
struct RequestScene {
    explicit RequestScene(uint32 lines = 1) noexcept {
        app.SetClock(clock.Function());
        REQUIRE(bench.chat.Send("go") && bench.chat.Ready());
        StringBuilder<1024> asked(bench.chat.allocator);
        asked.Append(R"({"type":"control_request","request_id":"q1","request":{)")
            .Append(R"("subtype":"can_use_tool","tool_name":"Bash","input":{"command":"ls)");
        for (uint32 line = 1; line < lines; ++line) {
            // 글꼴 대신 쓰는 것은 줄바꿈 문자를 모르므로 폭에서 접히게 길게 쓴다.
            asked.Append(" --one-more-option=with-a-value-that-fills-the-whole-line-of-the-card");
        }

        asked.Append("\"}}}");
        REQUIRE(bench.chat.Hear(asked.View()) && bench.chat.chat.Requests().Size() == 1);
        card = bench.scene.parts.Make<AssistantRequestCard>(bench.scene.view,
                                                            bench.chat.chat.Requests()[0].number);
        REQUIRE(card && card->Build() && card->Refresh(bench.chat.chat));
        app.SetRoot(card);
        Draw();
    }

    ~RequestScene() noexcept {
        app.SetRoot({});
    }

    float Draw(float room = 1000) noexcept {
        card->SetRoom(room);
        CHECK(card->Prepass(1));
        const float height = card->MeasureForWidth(Width).y;
        CHECK(app.UpdatePaintCache(ui::Geometry::Root({Width, height}, {}), 1));
        return height;
    }

    void Press(const ui::Element& element) noexcept {
        const Vec2 at = Place(element) + element.GetGeometry().size * 0.5f;
        CHECK(app.RoutePointer({ui::PointerEventType::Down, at, 1}));
        CHECK(app.RoutePointer({ui::PointerEventType::Up, at, 1}));
    }

    void Escape(bool repeat) noexcept {
        input::InputEvent key = input::InputEvent::KeyDown(input::Key::Escape);
        key.repeat = repeat;
        CHECK(app.RouteKey(0, key));
    }

    uint32 Answers() const noexcept {
        return bench.scene.actions.answers;
    }

    CardScene bench;
    ui::ManualClock clock{10};
    ui::Application app{bench.scene.allocator};
    SharedPtr<AssistantRequestCard> card;
};

// 다른 것을 누르려던 클릭이 방금 나타난 물음에 답하지 않는다.
TEST(AssistantRequestCard_IgnoresAClickRightAfterAppearing) {
    RequestScene scene;
    REQUIRE(scene.card->FirstButton());
    const ui::Element& reject = *scene.card->FirstButton();
    scene.clock.Advance(0.4);
    scene.Press(reject);
    CHECK(scene.Answers() == 0);
    scene.clock.Advance(0.2);
    scene.Press(reject);
    CHECK(scene.Answers() == 1);
    // 사라지기 전에 한 번 더 눌러도 답은 하나다.
    scene.Press(reject);
    CHECK(scene.Answers() == 1);
}

// 누르고 있는 Esc는 답이 아니다. 까닭 칸을 닫은 Esc가 이어서 거절하면 안 된다.
TEST(AssistantRequestCard_HeldEscapeIsNotAnAnswer) {
    RequestScene scene;
    scene.clock.Advance(1);
    REQUIRE(scene.app.SetFocus(0, scene.card->FirstButton()));
    scene.Escape(true);
    CHECK(scene.Answers() == 0);
    scene.Escape(false);
    CHECK(scene.Answers() == 1 && !scene.bench.scene.actions.hadNote);
}

// 적다가 닫은 까닭은 보이지 않으므로 거절과 함께 가지 않는다. 열려 있으면 함께 간다.
TEST(AssistantRequestCard_SendsOnlyTheReasonOnScreen) {
    for (const bool closes : {true, false}) {
        RequestScene scene;
        scene.clock.Advance(1);
        const ui::Element* const reject = scene.card->FirstButton().Get();
        REQUIRE(reject != nullptr && reject->Parent() != nullptr &&
                reject->Parent()->ChildCount() == 2);
        // 꺽쇠는 거절 단추와 한 칸에 있어 줄이 바뀌어도 떨어지지 않는다.
        const ui::Element& why = *reject->Parent()->ChildAt(1);
        CHECK(Place(why).x >= Place(*reject).x + reject->GetGeometry().size.x);
        CHECK(Place(why).x < Place(*reject).x + reject->GetGeometry().size.x + 12);
        scene.Press(why);
        scene.Draw();
        auto* const editor = ui::ElementCast<ui::EditableText>(scene.app.GetFocus(0).Get());
        REQUIRE(editor != nullptr && editor->SetText("use the other folder"));
        if (closes) {
            scene.Escape(false);
            scene.Draw();
            CHECK(scene.Answers() == 0);
        }

        scene.Press(*reject);
        CHECK(scene.Answers() == 1);
        CHECK(scene.bench.scene.actions.hadNote == !closes);
    }
}

// 창이 낮으면 명령이 안에서 스크롤하고, 머리와 답하는 단추는 카드 안에 남는다.
TEST(AssistantRequestCard_KeepsTheButtonsInALowWindow) {
    RequestScene scene(40);
    const float whole = scene.Draw();
    const float low = scene.Draw(220);
    CHECK(whole > 400 && IsNear(low, 220));
    const ui::Element& button = *scene.card->FirstButton();
    CHECK(Place(button).y + button.GetGeometry().size.y <= low);
    CHECK(Place(button).y > 100);
    // 더 낮아도 내용 몇 줄과 단추는 남는다.
    const float least = scene.Draw(10);
    CHECK(least > 80 && least < 220);
    CHECK(Place(button).y + button.GetGeometry().size.y <= least);
    // 자리가 다시 나면 돌아온다.
    CHECK(IsNear(scene.Draw(), whole));
}

// 제목이 여러 줄이어도 아이콘과 남은 수는 첫 줄의 가운데에 있다.
TEST(AssistantRequestCard_KeepsTheMarksOnTheFirstLine) {
    RequestScene scene;
    scene.card->SetWaiting(2);
    scene.Draw();
    const ui::TextLabel* const title = FindLabel(*scene.card, "Claude Code wants to run a command");
    const ui::TextLabel* const more = FindLabel(*scene.card, "+2 more");
    REQUIRE(title != nullptr && more != nullptr);
    const float line = title->LineStride();
    CHECK(IsNear(line, 14.3f));
    CHECK(IsNear(Place(*more).y + more->LineStride() * 0.5f, Place(*title).y + line * 0.5f));
    // 남은 수가 없으면 제목이 그 자리까지 쓴다.
    const float narrow = title->GetGeometry().size.x;
    scene.card->SetWaiting(0);
    scene.Draw();
    CHECK(IsNear(Place(*title).x + title->GetGeometry().size.x, Width - 14));
    CHECK(title->GetGeometry().size.x > narrow);
}

// 뒤에 기다리는 물음이 있으면 그 수가 보인다.
TEST(AssistantRequestCard_TellsHowManyMoreWait) {
    RequestScene scene;
    scene.card->SetWaiting(2);
    scene.Draw();
    const ui::TextLabel* const more = FindLabel(*scene.card, "+2 more");
    REQUIRE(more != nullptr);
    CHECK(Place(*more).x + more->GetGeometry().size.x <= Width);
    scene.card->SetWaiting(0);
    scene.Draw();
    CHECK(FindLabel(*scene.card, "+2 more") == nullptr);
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
