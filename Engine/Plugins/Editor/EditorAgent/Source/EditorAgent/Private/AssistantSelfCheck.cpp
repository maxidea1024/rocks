#include "AssistantSelfCheck.h"

#include "AgentChat.h"
#include "AgentChatLibrary.h"
#include "AgentChatPreferences.h"
#include "AgentChatScript.h"
#include "AgentPicture.h"
#include "AssistantBlock.h"
#include "AssistantComposer.h"
#include "AssistantPanel.h"
#include "AssistantRequestCard.h"
#include "AssistantSetupCard.h"
#include "AssistantTranscript.h"
#include "EditorAgentLog.h"
#include "EditorAgentService.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <RasterCodec/RasterDecode.h>
#include <UiCore/Element.h>
#include <UiFramework/Scrolling/ScrollView.h>

namespace rocks::editor {

namespace {

// 자리를 견주는 여유(논리 픽셀)다.
constexpr float LayoutTolerance = 1.0f;
// 대본 하나가 끝날 때까지의 주고받기보다 넉넉하다.
constexpr uint32 MaxScriptSteps = 32;
constexpr StringView ChatTitle = "Lamp above the crate";
constexpr StringView ChatFileName = "AssistantChat.ppm";
constexpr StringView PictureFileName = "AssistantPicture.ppm";
constexpr StringView RequestFileName = "AssistantRequest.ppm";
constexpr StringView GlassFileName = "AssistantRequestGlass.ppm";

// 제목, 표, 목록, 코드와 도구를 모두 쓰는 답이다.
constexpr StringView FirstAnswer =
    R"({"type":"system","subtype":"init","session_id":"self-test"}
{"type":"assistant","message":{"content":[{"type":"text","text":"I will look at the level first."},{"type":"tool_use","id":"t1","name":"mcp__rocks__list_objects","input":{"title":"List the objects in the level"}},{"type":"tool_use","id":"t2","name":"mcp__rocks__edit","input":{"title":"Add a warm lamp above the wooden crate and turn its shadows on","ops":[1,2]}}]}}
{"type":"user","message":{"content":[{"type":"tool_result","tool_use_id":"t1","content":[{"type":"text","text":"3 objects"}]},{"type":"tool_result","tool_use_id":"t2","content":[{"type":"text","text":"created #12"}]}]}}
{"type":"assistant","message":{"content":[{"type":"text","text":"## Lamp added\n\nThe lamp hangs **above** the crate, and `castShadows` is on.\n\n| Object | Change |\n|---|---|\n| Lamp | Added at 2.4 m |\n| Crate | Not changed |\n\n1. Press **Tryout** to see it.\n2. Tell me when it is too bright.\n\n```json\n{\n  \"intensity\": 1800,\n  \"castShadows\": true\n}\n```"}]}}
{"type":"result","subtype":"success","is_error":false})";
// 명령을 돌려도 되는지 묻고 기다린다.
constexpr StringView AskingAnswer =
    R"({"type":"assistant","message":{"content":[{"type":"tool_use","id":"t3","name":"Bash","input":{"command":"python Tools/check_lamps.py --level Maps/SelfTest --verbose"}}]}}
{"type":"control_request","request_id":"q1","request":{"subtype":"can_use_tool","tool_name":"Bash","tool_use_id":"t3","description":"Check every lamp in the level","input":{"command":"python Tools/check_lamps.py --level Maps/SelfTest --verbose"},"permission_suggestions":[{"type":"addRules","behavior":"allow","rules":[{"toolName":"Bash","ruleContent":"python"}]}]}})";
constexpr StringView LastAnswer =
    R"({"type":"user","message":{"content":[{"type":"tool_result","tool_use_id":"t3","content":[{"type":"text","text":"3 lamps, 0 problems"}]}]}}
{"type":"assistant","message":{"content":[{"type":"text","text":"Every lamp is fine."}]}}
{"type":"result","subtype":"success","is_error":false})";

Box2<float> BoundsOf(const ui::Element& element) noexcept {
    auto bounds = element.GetGeometry().WindowBounds();
    return bounds ? bounds.Value() : Box2<float>{};
}

// element와 그 안에 보이는 것이 모두 room의 폭 안에 있는지다.
bool StaysInWidth(const ui::Element& element, const Box2<float>& room) noexcept {
    const ui::Visibility shown = element.GetVisibility();
    if (shown == ui::Visibility::Collapsed || shown == ui::Visibility::Hidden) {
        return true;
    }

    const Box2<float> bounds = BoundsOf(element);
    if (bounds.Size().x > 0 && (bounds.min.x < room.min.x - LayoutTolerance ||
                                bounds.max.x > room.max.x + LayoutTolerance)) {
        Log::Error(LogEditorAgent, "{Element} spans {Left} to {Right} in a room of {From} to {To}",
                   element.GetType().name, bounds.min.x, bounds.max.x, room.min.x, room.max.x);
        return false;
    }

    for (const SharedPtr<ui::Element>& child : element.ActiveChildren()) {
        if (child && !StaysInWidth(*child, room)) {
            return false;
        }
    }

    return true;
}

bool StaysInHeight(const ui::Element& element, const Box2<float>& room) noexcept {
    const Box2<float> bounds = BoundsOf(element);
    return bounds.min.y >= room.min.y - LayoutTolerance &&
           bounds.max.y <= room.max.y + LayoutTolerance;
}

// 대화의 블록 안에서 보이는 것이 모두 제 부모의 높이 안에 있는지다. 넘치면 아래의 것과 겹쳐 보인다.
bool NestsInHeight(const ui::Element& element, bool isInBlock) noexcept {
    const Box2<float> room = BoundsOf(element);
    const bool scrolls = ui::ElementCast<ui::ScrollView>(&element) != nullptr;
    const bool isBlock = isInBlock || ui::ElementCast<AssistantBlock>(&element) != nullptr;
    for (const SharedPtr<ui::Element>& child : element.ActiveChildren()) {
        const ui::Visibility shown = child ? child->GetVisibility() : ui::Visibility::Collapsed;
        if (shown == ui::Visibility::Collapsed || shown == ui::Visibility::Hidden) {
            continue;
        }

        if (isBlock && !scrolls && !StaysInHeight(*child, room)) {
            Log::Error(LogEditorAgent, "{Child} leaves the height of {Parent}",
                       child->GetType().name, element.GetType().name);
            return false;
        }

        if (!NestsInHeight(*child, isBlock)) {
            return false;
        }
    }

    return true;
}

// 두 색이 갈마드는 PNG다.
bool MakePicture(Allocator& allocator, Array<uint8>& png) noexcept {
    constexpr uint32 Width = 320;
    constexpr uint32 Height = 180;
    constexpr uint32 Tile = 20;
    raster::RasterImage image(allocator);
    image.format = raster::PixelFormat::RGBA8;
    image.width = Width;
    image.height = Height;
    if (!image.pixels.TryResize(usize{Width} * Height * 4)) {
        return false;
    }

    for (usize index = 0; index < usize{Width} * Height; ++index) {
        const bool odd = (index % Width / Tile + index / Width / Tile) % 2 != 0;
        uint8* const pixel = image.pixels.Data() + index * 4;
        pixel[0] = odd ? 255 : 0;
        pixel[1] = 160;
        pixel[2] = odd ? 0 : 255;
        pixel[3] = 255;
    }

    return static_cast<bool>(WriteAgentPicture(allocator, image, AgentPictureMaxSide, png));
}

} // namespace

bool CheckAssistantPanel(EditorAgentService& service, AssistantPanel& panel,
                         const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogEditorAgent, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };
    if (!context.drawFrames.IsBound()) {
        return passed;
    }

    const auto settle = [&]() noexcept {
        for (uint32 step = 0; step < MaxScriptSteps && service.Library().NeedsUpdate(); ++step) {
            service.Update();
        }

        // 배치가 한 프레임 늦게 맞는 것이 있어 두 번 그린다.
        for (uint32 frame = 0; frame < 2; ++frame) {
            service.Update();
            if (!context.drawFrames.Execute()) {
                return false;
            }
        }

        return true;
    };
    const auto capture = [&](StringView fileName) noexcept {
        return !context.capture.IsBound() || context.capture.Execute(fileName);
    };
    const auto fits = [&panel]() noexcept {
        const Box2<float> room = BoundsOf(panel);
        return StaysInWidth(panel.Transcript(), room) && NestsInHeight(panel.Transcript(), false) &&
               StaysInWidth(panel.Composer(), room) &&
               (!panel.Request() ||
                (StaysInWidth(*panel.Request(), room) && StaysInHeight(*panel.Request(), room)));
    };

    SystemAllocator allocator;
    const StringView answers[] = {FirstAnswer, AskingAnswer, LastAnswer};
    const AgentChatScript script{.answers = answers, .title = ChatTitle};
    service.Rehearse(&script);
    // 끝난 프로그램의 대본이 남지 않도록 어느 길로 나가든 대화를 버린다.
    const auto leave = [&]() noexcept {
        service.Preferences().Preview({});
        service.Rehearse(nullptr);
        return expect(settle(), "the Assistant returns to the chats of the project") && passed;
    };
    if (!expect(settle() && service.Library().Current() != nullptr &&
                    service.Library().Current()->Chat() != nullptr,
                "the Assistant opens a new chat")) {
        return leave();
    }

    AgentChatSession& session = *service.Library().Current();
    AgentChat& chat = *session.Chat();
    const auto say = [&](StringView text) noexcept {
        const bool sent = service.Library().Send(text, Array<AgentChatAttachment>(allocator));
        // 대본은 레벨 도구에 이어지지 않는다. 컴퓨터가 느리면 그것을 알리는 줄이 끼어든다.
        session.toldNoEditor = true;
        return sent && settle();
    };
    if (!expect(say("Put a warm lamp above the crate") && !chat.IsWorking(),
                "the scripted agent answers in the Assistant")) {
        return leave();
    }

    expect(chat.Title() == ChatTitle, "the chat takes the title the agent gives");
    expect(panel.Transcript().BlockCount() >= 3 &&
               panel.Setup().GetVisibility() == ui::Visibility::Collapsed,
           "the answer and its actions are shown");
    expect(fits(), "the answer stays inside the Assistant");
    // 배치하면서 배치를 다시 요청하는 것이 있으면 가만히 둔 창이 끝없이 다시 그려진다.
    expect(!panel.IsLayoutPending(), "the Assistant rests once the answer is shown");
    expect(capture(ChatFileName), "the Assistant is captured with an answer");

    // 도구가 찍은 그림은 끝난 도구에도 붙는다. 펼친 줄의 자세한 내용이 그 아래에 있다.
    Array<uint8> png(allocator);
    if (expect(MakePicture(allocator, png), "a picture is made")) {
        chat.AddToolPicture("t2", png.View());
        for (const AgentChatEntry& entry : chat.Entries()) {
            if (entry.tool) {
                chat.SetFold(entry.number, AgentChatFold::Open);
            }
        }

        panel.Transcript().HoldPlace();
        expect(settle() && fits(), "the opened actions and their picture stay inside their card");
        expect(capture(PictureFileName), "the Assistant is captured with a picture");
    }

    if (expect(say("Check the lamps") && chat.Requests().Size() == 1 && panel.Request(),
               "the Assistant asks before a command runs")) {
        expect(fits(), "the request stays inside the Assistant");
        expect(capture(RequestFileName), "the Assistant is captured with a request");
        service.Preferences().Preview(AgentChatLook::Glass);
        expect(settle() && fits(), "the request stays inside the Assistant made of glass");
        expect(capture(GlassFileName), "the Assistant is captured with a request made of glass");
        chat.Answer(chat.Requests()[0].number, 0, {});
        expect(settle() && !panel.Request() && !chat.IsWorking(),
               "the answered request goes away and the agent finishes");
    }

    return leave();
}

} // namespace rocks::editor
