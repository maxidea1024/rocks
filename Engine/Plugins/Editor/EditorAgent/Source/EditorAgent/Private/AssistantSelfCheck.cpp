#include "AssistantSelfCheck.h"

#include "AgentChat.h"
#include "AgentChatLibrary.h"
#include "AgentChatPreferences.h"
#include "AgentChatScript.h"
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
#include <UiCore/Element.h>

namespace rocks::editor {

namespace {

// 자리를 견주는 여유(논리 픽셀)다.
constexpr float LayoutTolerance = 1.0f;
// 대본 하나가 끝날 때까지의 주고받기보다 넉넉하다.
constexpr uint32 MaxScriptSteps = 32;
constexpr StringView ChatTitle = "Lamp above the crate";
constexpr StringView ChatFileName = "AssistantChat.ppm";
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
        return StaysInWidth(panel.Transcript(), room) && StaysInWidth(panel.Composer(), room) &&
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
    expect(capture(ChatFileName), "the Assistant is captured with an answer");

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
