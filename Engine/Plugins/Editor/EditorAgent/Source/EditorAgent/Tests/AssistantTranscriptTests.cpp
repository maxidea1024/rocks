#include "../Private/AssistantChatList.h"
#include "../Private/AssistantTranscript.h"
#include "AgentChatScene.h"
#include "AssistantBlockScene.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <UiCore/Geometry.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Text/RichText/RichText.h>

// 대화 본문의 시험이다(Docs/Design/EditorAgent 1.2.4절): 긴 대화에서 보이는 것만 만들기, 따라가기,
// 펼칠 때 제자리, 다른 대화를 보고 돌아온 자리, 화면 밖의 말 찾기.

namespace rocks::editor {

namespace assistant_transcript_tests_file {

constexpr Vec2 ViewSize{500, 600};
constexpr float CoveredTop = 42.0f;
constexpr float CoveredBottom = 120.0f;

bool IsNear(float left, float right) noexcept {
    return math::Abs(left - right) < 0.5f;
}

struct TranscriptScene {
    TranscriptScene() noexcept {
        transcript = blocks.parts.Make<AssistantTranscript>(blocks.view);
        REQUIRE(transcript && transcript->Build());
        app.SetRoot(transcript);
        REQUIRE(chat.Send("start") && chat.Ready());
        Open(chat);
    }

    ~TranscriptScene() noexcept {
        app.SetRoot({});
    }

    void Open(agent_chat_test::ChatScene& opened) noexcept {
        shown = &opened;
        blocks.actions.chat = &opened.chat;
    }

    void Draw() noexcept {
        DrawIn(ui::Geometry::Root(ViewSize, {}));
    }

    void DrawIn(const ui::Geometry& geometry) noexcept {
        REQUIRE(transcript->Refresh(shown->chat));
        REQUIRE(app.UpdatePaintCache(geometry, 1));
    }

    // 떠 있는 제목 줄과 입력 칸이 위아래를 가리지 않는 단색 모양과, 가리는 유리 모양이다. 글이
    // 보이는 자리는 같다.
    void DrawSolid() noexcept {
        transcript->SetInsets(0, 0);
        DrawIn(ui::Geometry::Root({ViewSize.x, ViewSize.y - CoveredTop - CoveredBottom},
                                  {1, 0, 0, 1, 0, CoveredTop}));
    }

    void DrawGlass(float bottom = CoveredBottom) noexcept {
        transcript->SetInsets(CoveredTop, bottom);
        Draw();
    }

    static float Top(const ui::Element& element) noexcept {
        return element.GetGeometry().render.Apply(Vec2{}).y;
    }

    static float Bottom(const ui::Element& element) noexcept {
        return Top(element) + element.GetGeometry().size.y;
    }

    // 에이전트가 말한다. 차례를 끝내지 않는다.
    static bool Answer(agent_chat_test::ChatScene& chat, StringView text) noexcept {
        StringBuilder<512> line(chat.allocator);
        line.Append(R"({"type":"assistant","message":{"content":[{"type":"text","text":")")
            .Append(text)
            .Append(R"("}]}})");
        return line.Status() && chat.Hear(line.View());
    }

    // 묻고 답한 차례를 count번 더한다. 답의 길이가 저마다 다르다.
    static bool Talk(agent_chat_test::ChatScene& chat, uint32 count) noexcept {
        for (uint32 turn = 0; turn < count; ++turn) {
            StringBuilder<512> text(chat.allocator);
            if (!text.TryAppendFormat("answer {} ", turn)) {
                return false;
            }

            for (uint32 word = 0; word < turn * 7 % 5 * 30; ++word) {
                text.Append("word ");
            }

            const bool isFirst = turn == 0 && chat.chat.IsWorking();
            if (!(isFirst || chat.Send("question")) || !Answer(chat, text.View()) ||
                !chat.FinishTurn()) {
                return false;
            }
        }

        return true;
    }

    AssistantChatList& List() const noexcept {
        return transcript->List();
    }

    usize BuiltBlocks() const noexcept {
        usize built = 0;
        for (usize index = 0; index < transcript->BlockCount(); ++index) {
            built += transcript->BlockAt(index) != nullptr ? 1 : 0;
        }

        return built;
    }

    assistant_test::BlockScene blocks;
    ui::Application app{blocks.allocator};
    SharedPtr<AssistantTranscript> transcript;
    agent_chat_test::ChatScene chat{false};
    agent_chat_test::ChatScene* shown = nullptr;
};

} // namespace assistant_transcript_tests_file

using namespace assistant_transcript_tests_file;
using assistant_test::ShowsText;

// 대화가 길어도 화면에 보이는 것만 만들고, 훑어본 뒤에도 정한 수만 남긴다.
TEST(AssistantTranscript_BuildsOnlyWhatIsShown) {
    TranscriptScene scene;
    REQUIRE(TranscriptScene::Talk(scene.chat, 300));
    scene.Draw();
    CHECK(scene.transcript->BlockCount() == 900);
    CHECK(scene.List().RowCount() < 40);
    CHECK(scene.BuiltBlocks() <= scene.List().RowCount());
    CHECK(scene.transcript->IsFollowing());
    CHECK(scene.transcript->BlockAt(899) != nullptr && scene.transcript->BlockAt(0) == nullptr);

    for (uint32 page = 0; page < 60; ++page) {
        scene.transcript->ScrollPage(false);
        scene.Draw();
    }

    CHECK(!scene.transcript->IsFollowing());
    CHECK(scene.BuiltBlocks() <= scene.List().RowCount() + AssistantTranscript::KeptBlocks);
    scene.transcript->ScrollToStart();
    scene.Draw();
    CHECK(scene.List().ScrollOffset() == 0 && scene.transcript->BlockAt(0) != nullptr);
    scene.transcript->Follow();
    scene.Draw();
    CHECK(scene.transcript->IsFollowing() && scene.List().ScrollDistanceRemaining() < 1);
}

// 맨 아래를 보고 있으면 답을 따라간다. 위로 올렸으면 보던 글이 움직이지 않고, 화면 밖의 답은 고치지
// 않는다.
TEST(AssistantTranscript_FollowsOnlyFromTheEnd) {
    TranscriptScene scene;
    REQUIRE(TranscriptScene::Talk(scene.chat, 40) && scene.chat.Send("more"));
    scene.Draw();
    REQUIRE(TranscriptScene::Answer(scene.chat, "one two three"));
    scene.Draw();
    CHECK(scene.transcript->IsFollowing() && scene.List().ScrollDistanceRemaining() < 1);

    scene.transcript->ScrollPage(false);
    scene.transcript->ScrollPage(false);
    scene.Draw();
    REQUIRE(!scene.transcript->IsFollowing() && scene.transcript->Here());
    const ui::ListPlace before = *scene.transcript->Here();
    const uint64 bound = scene.List().Stats().rowsCreated + scene.List().Stats().rowsReused;
    REQUIRE(TranscriptScene::Answer(scene.chat, "four") && scene.chat.FinishTurn());
    scene.Draw();
    CHECK(scene.transcript->Here() && *scene.transcript->Here() == before);
    CHECK(scene.List().Stats().rowsCreated + scene.List().Stats().rowsReused == bound);
}

// 카드를 펼쳐도 누른 자리가 그대로다. 맨 아래를 보고 있었어도 밀려 올라가지 않는다.
TEST(AssistantTranscript_KeepsThePlaceWhenACardOpens) {
    TranscriptScene scene;
    REQUIRE(TranscriptScene::Talk(scene.chat, 20) && scene.chat.Send("list"));
    for (const StringView id : {StringView("b1"), StringView("b2"), StringView("b3")}) {
        StringBuilder<512> line(scene.blocks.allocator);
        line.Append(R"({"type":"assistant","message":{"content":[{"type":"tool_use","id":")")
            .Append(id)
            .Append(R"(","name":"Bash","input":{"command":"ls"}}]}})");
        REQUIRE(line.Status() && scene.chat.Hear(line.View()));
        line.Clear();
        line.Append(R"({"type":"user","message":{"content":[{"type":"tool_result","tool_use_id":")")
            .Append(id)
            .Append(R"(","content":"ok"}]}})");
        REQUIRE(line.Status() && scene.chat.Hear(line.View()));
    }

    REQUIRE(scene.chat.FinishTurn());
    scene.Draw();
    uint64 card = 0;
    for (const AgentChatEntry& entry : scene.chat.chat.Entries()) {
        card = card == 0 && entry.tool ? entry.number : card;
    }

    const usize at = scene.transcript->BlockCount() - 2;
    AssistantBlock* const block = scene.transcript->BlockAt(at);
    REQUIRE(card != 0 && block != nullptr);
    const float top = block->GetGeometry().render.Apply(Vec2{}).y;
    const float height = block->GetGeometry().size.y;
    scene.transcript->HoldPlace();
    scene.chat.chat.SetCardFold(card, AgentChatFold::Open);
    scene.Draw();
    CHECK(block->GetGeometry().size.y > height + 30);
    CHECK(IsNear(block->GetGeometry().render.Apply(Vec2{}).y, top));
    CHECK(!scene.transcript->IsFollowing());
}

// 다른 대화를 보고 돌아오면 보던 자리다. 그 사이에 글이 늘었어도 그렇다.
TEST(AssistantTranscript_ReturnsToThePlace) {
    TranscriptScene scene;
    agent_chat_test::ChatScene other{false};
    REQUIRE(TranscriptScene::Talk(scene.chat, 50));
    REQUIRE(other.Send("start") && other.Ready() && TranscriptScene::Talk(other, 3));
    scene.Draw();
    CHECK(!scene.transcript->Here());
    for (uint32 page = 0; page < 5; ++page) {
        scene.transcript->ScrollPage(false);
        scene.Draw();
    }

    const Optional<ui::ListPlace> place = scene.transcript->Here();
    REQUIRE(place && place->key);
    scene.transcript->Clear();
    CHECK(scene.transcript->BlockCount() == 0 && scene.List().RowCount() == 0);
    scene.Open(other);
    scene.Draw();
    CHECK(scene.transcript->BlockCount() == 9 && scene.transcript->IsFollowing());

    REQUIRE(TranscriptScene::Talk(scene.chat, 2));
    scene.transcript->Clear();
    scene.transcript->GoTo(*place);
    scene.Open(scene.chat);
    scene.Draw();
    REQUIRE(scene.transcript->Here());
    CHECK(scene.transcript->Here()->key == place->key);
    CHECK(IsNear(static_cast<float>(scene.transcript->Here()->offset),
                 static_cast<float>(place->offset)));
}

// 떠 있는 것에 가려지는 띠가 있어도 맨 위와 맨 아래의 글은 가려지지 않는다. 띠가 커지면 맨 아래를
// 따라간다.
TEST(AssistantTranscript_KeepsTheEndsClearOfWhatFloats) {
    TranscriptScene scene;
    REQUIRE(TranscriptScene::Talk(scene.chat, 40));
    scene.DrawGlass();
    const usize last = scene.transcript->BlockCount() - 1;
    REQUIRE(scene.transcript->IsFollowing() && scene.transcript->BlockAt(last) != nullptr);
    const float end = TranscriptScene::Bottom(*scene.transcript->BlockAt(last));
    CHECK(end <= ViewSize.y - CoveredBottom && end > ViewSize.y - CoveredBottom - 40);

    // 여러 줄 입력이나 허락 카드가 아래를 더 가린다.
    scene.DrawGlass(CoveredBottom + 100);
    REQUIRE(scene.transcript->IsFollowing());
    CHECK(IsNear(TranscriptScene::Bottom(*scene.transcript->BlockAt(last)), end - 100));

    scene.transcript->ScrollToStart();
    scene.DrawGlass(CoveredBottom);
    REQUIRE(scene.transcript->BlockAt(0) != nullptr);
    const float start = TranscriptScene::Top(*scene.transcript->BlockAt(0));
    CHECK(start >= CoveredTop && start < CoveredTop + 40);

    // 막대의 길도 가려지지 않는다.
    const Vec4 padding = scene.List().GetScrollbarPadding();
    CHECK(padding.y >= CoveredTop && padding.w >= CoveredBottom);
    scene.DrawSolid();
    CHECK(scene.List().GetScrollbarPadding().y < CoveredTop);
}

// 모양을 바꿔도 보던 글이 창에서 제자리다. 한 화면을 넘기면 가려진 만큼 덜 넘긴다.
TEST(AssistantTranscript_KeepsThePlaceWhenTheLookChanges) {
    TranscriptScene scene;
    REQUIRE(TranscriptScene::Talk(scene.chat, 60));
    scene.DrawSolid();
    for (uint32 page = 0; page < 4; ++page) {
        scene.transcript->ScrollPage(false);
        scene.DrawSolid();
    }

    // 온전히 보이는 첫 블록을 본다.
    usize middle = 0;
    float at = 0;
    for (usize index = 0; index < scene.transcript->BlockCount(); ++index) {
        const AssistantBlock* const block = scene.transcript->BlockAt(index);
        if (block != nullptr && block->GetGeometry().size.y > 0 &&
            TranscriptScene::Top(*block) > CoveredTop + 60 && middle == 0) {
            middle = index;
            at = TranscriptScene::Top(*block);
        }
    }

    REQUIRE(middle != 0);
    scene.DrawGlass();
    REQUIRE(scene.transcript->BlockAt(middle) != nullptr);
    CHECK(IsNear(TranscriptScene::Top(*scene.transcript->BlockAt(middle)), at));
    scene.DrawSolid();
    REQUIRE(scene.transcript->BlockAt(middle) != nullptr);
    CHECK(IsNear(TranscriptScene::Top(*scene.transcript->BlockAt(middle)), at));

    scene.DrawGlass();
    const double before = scene.List().ScrollOffset();
    scene.transcript->ScrollPage(false);
    const double step = before - scene.List().ScrollOffset();
    CHECK(step > 0 && step < ViewSize.y - CoveredTop - CoveredBottom);
}

// 찾기 칸을 열면 맨 위의 글이 칸 밑으로 내려오고, 닫으면 돌아간다. 막대의 길은 그대로다.
TEST(AssistantTranscript_MovesOutFromUnderTheFindBar) {
    constexpr float FindRoom = 41;
    TranscriptScene scene;
    REQUIRE(TranscriptScene::Talk(scene.chat, 40));
    scene.DrawGlass();
    scene.transcript->ScrollToStart();
    scene.DrawGlass();
    REQUIRE(scene.transcript->BlockAt(0) != nullptr);
    const float start = TranscriptScene::Top(*scene.transcript->BlockAt(0));
    const Vec4 padding = scene.List().GetScrollbarPadding();

    scene.transcript->SetInsets(CoveredTop, CoveredBottom, FindRoom);
    scene.Draw();
    scene.Draw();
    REQUIRE(scene.transcript->BlockAt(0) != nullptr);
    CHECK(IsNear(TranscriptScene::Top(*scene.transcript->BlockAt(0)), start + FindRoom));
    CHECK(scene.List().GetScrollbarPadding() == padding);

    scene.DrawGlass();
    scene.DrawGlass();
    REQUIRE(scene.transcript->BlockAt(0) != nullptr);
    CHECK(IsNear(TranscriptScene::Top(*scene.transcript->BlockAt(0)), start));
}

// 찾은 말은 떠 있는 것에 가려지지 않은 자리에 보인다.
TEST(AssistantTranscript_FindsClearOfWhatFloats) {
    TranscriptScene scene;
    REQUIRE(TranscriptScene::Talk(scene.chat, 60));
    scene.DrawGlass();
    REQUIRE(scene.transcript->Find("answer 7 ", scene.chat.chat));
    scene.DrawGlass();
    scene.DrawGlass();
    bool isClear = false;
    for (usize index = 0; index < scene.transcript->BlockCount(); ++index) {
        const AssistantBlock* const block = scene.transcript->BlockAt(index);
        isClear = isClear || (index / 3 == 7 && block != nullptr &&
                              TranscriptScene::Top(*block) >= CoveredTop &&
                              TranscriptScene::Top(*block) < ViewSize.y - CoveredBottom);
    }

    CHECK(isClear);
}

// 만들지 않은 앞쪽의 말도 찾아서 보인다. 찾는 동안 새 답이 와도 보던 자리가 움직이지 않는다.
TEST(AssistantTranscript_FindsWhatIsNotShown) {
    TranscriptScene scene;
    REQUIRE(TranscriptScene::Talk(scene.chat, 100));
    REQUIRE(TranscriptScene::Talk(scene.chat, 1));
    scene.Draw();
    REQUIRE(scene.transcript->Find("ANSWER 7", scene.chat.chat));
    const auto shows = [&](uint32 current, uint32 total) noexcept {
        const Optional<ui::SearchResultInfo> result = scene.transcript->FindResult();
        return result && result->current == current && result->total == total;
    };

    // 7과 70–79다. 보던 자리 뒤에는 없으므로 마지막 것이다.
    CHECK(shows(11, 11));
    scene.Draw();
    const auto isShown = [&](usize turn) noexcept {
        const AssistantBlock* const block = scene.transcript->BlockAt(turn * 3 + 1);
        if (block == nullptr || !block->Parent()) {
            return false;
        }

        const float top = block->GetGeometry().render.Apply(Vec2{}).y;
        return top > 0 && top < ViewSize.y;
    };

    CHECK(isShown(79) && !scene.transcript->IsFollowing());
    scene.transcript->StepFind(true);
    CHECK(shows(1, 11));
    scene.Draw();
    CHECK(isShown(7));

    const double offset = scene.List().ScrollOffset();
    REQUIRE(scene.chat.Send("more") && TranscriptScene::Answer(scene.chat, "answer 7"));
    scene.Draw();
    CHECK(shows(1, 12) && isShown(7));
    CHECK(IsNear(static_cast<float>(scene.List().ScrollOffset() - offset), 0.0f));

    REQUIRE(scene.transcript->Find({}, scene.chat.chat));
    CHECK(!scene.transcript->FindResult());
}

// 초점이 든 블록이 화면 밖으로 나가면 대화가 초점을 받는다. 그래야 Esc가 답을 멈춘다.
TEST(AssistantTranscript_GivesFocusBackWhenABlockLeaves) {
    TranscriptScene scene;
    REQUIRE(TranscriptScene::Talk(scene.chat, 30));
    scene.Draw();
    const usize last = scene.transcript->BlockCount() - 1;
    AssistantBlock* const tools = scene.transcript->BlockAt(last);
    REQUIRE(tools != nullptr && tools->ChildCount() > 0);
    const SharedPtr<ui::Element> row = tools->ChildRefAt(0);
    REQUIRE(scene.app.SetFocus(0, row->ChildRefAt(0)));
    REQUIRE(scene.app.GetFocus(0));
    scene.Draw();
    CHECK(scene.blocks.actions.inputFocuses == 0);
    scene.transcript->ScrollToStart();
    scene.Draw();
    // 입력 칸으로 튀지 않는다. 대화가 받으므로 PageUp과 End가 그대로 듣는다.
    const SharedPtr<ui::Element> focus = scene.app.GetFocus(0);
    CHECK(scene.blocks.actions.inputFocuses == 0);
    REQUIRE(ui::ElementCast<ui::ListView>(focus.Get()) != nullptr);
    CHECK(focus->SupportsKeyboardFocus());
    // 다른 곳으로 가면 다시 초점을 받지 않는다. 빈 곳을 누르면 입력 칸이 받아야 하기 때문이다.
    REQUIRE(scene.app.SetFocus(0, SharedPtr<ui::Element>()));
    CHECK(!focus->SupportsKeyboardFocus());
}

ui::RichText* FindRich(const ui::Element& root) noexcept {
    for (usize index = 0; index < root.ChildCount(); ++index) {
        ui::Element* const child = root.ChildAt(index);
        ui::RichText* const own = ui::ElementCast<ui::RichText>(child);
        if (ui::RichText* const found = own != nullptr ? own : FindRich(*child)) {
            return found;
        }
    }

    return nullptr;
}

// 고른 글이 화면 밖으로 나가도 Ctrl+C로 복사되고, 돌아오면 그 글이 다시 초점을 받는다.
TEST(AssistantTranscript_CopiesTheSelectionOutOfView) {
    TranscriptScene scene;
    REQUIRE(TranscriptScene::Talk(scene.chat, 30));
    scene.Draw();
    // 마지막 답이다. 그 뒤에 차례의 단추 줄이 있다.
    AssistantBlock* const answer = scene.transcript->BlockAt(scene.transcript->BlockCount() - 2);
    REQUIRE(answer != nullptr);
    ui::RichText* const rich = FindRich(*answer);
    REQUIRE(rich != nullptr);
    static bool copied;
    copied = false;
    rich->SetPlatform({.writeClipboardText = [](StringView text) noexcept {
        copied = text == "answer";
        return Result<void>::Success();
    }});
    REQUIRE(rich->Select(0, 6) && scene.app.SetFocus(0, *rich));
    scene.transcript->ScrollToStart();
    scene.Draw();
    CHECK(ui::Application::Find(*rich) == nullptr);
    input::InputEvent control = input::InputEvent::KeyDown(input::Key::LeftControl);
    CHECK(scene.app.RouteKey(0, control));
    CHECK(scene.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::C)));
    CHECK(scene.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::C)));
    CHECK(scene.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl)));
    CHECK(copied);
    scene.transcript->Follow();
    scene.Draw();
    CHECK(scene.app.GetFocus(0).Get() == rich);
}

// 답이 오기 전에 에디터가 닫힌 차례는 말풍선만 남지 않고 까닭을 말한다. 복사할 답은 없다.
TEST(AssistantTranscript_TellsWhyThereIsNoAnswer) {
    TranscriptScene scene;
    agent_chat_test::ChatScene old(false);
    Array<AgentChatTurn> turns(old.allocator);
    AgentChatTurn turn;
    turn.number = 4;
    REQUIRE(turns.TryPushBack(turn));
    Array<AgentChatEntry> entries(old.allocator);
    AgentChatEntry said(old.allocator);
    said.number = 9;
    said.turn = 4;
    REQUIRE(said.text.TryAssign("hello") && entries.TryPushBack(Move(said)));
    old.chat.Restore(Move(turns), Move(entries), "c7", "Old", true);
    scene.transcript->Clear();
    scene.Open(old);
    scene.Draw();
    CHECK(ShowsText(*scene.transcript, "The editor closed before this ended"));
    CHECK(scene.transcript->BlockCount() == 2);
}

// 에디터와의 연결은 대화의 내용이 아니다. 대화가 그대로여도 연결이 달라지면 알림 카드가 바뀐다.
TEST(AssistantTranscript_FollowsTheEditorLink) {
    TranscriptScene scene;
    REQUIRE(TranscriptScene::Talk(scene.chat, 1));
    scene.chat.chat.Report(AgentChatFault::NoEditor, {});
    scene.Draw();
    CHECK(ShowsText(*scene.transcript, "Reconnect"));
    scene.blocks.actions.link = AgentChatEditorLink::Connecting;
    scene.Draw();
    CHECK(ShowsText(*scene.transcript, "Connecting…"));
    CHECK(!ShowsText(*scene.transcript, "Reconnect"));
    scene.blocks.actions.link = AgentChatEditorLink::Connected;
    scene.Draw();
    CHECK(ShowsText(*scene.transcript, "Connected"));
}

} // namespace rocks::editor
