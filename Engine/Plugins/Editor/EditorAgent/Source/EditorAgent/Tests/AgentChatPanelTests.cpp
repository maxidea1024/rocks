#include "AgentChatFakeLink.h"

#include "../Private/AgentChatPanel.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/TextContext.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

using namespace rocks;

// 대화 패널의 시험이다: 보내기, 답과 상태, 에이전트 고르기, 허락 단추.
namespace agent_chat_panel_tests_file {

using editor::AgentChat;
using editor::AgentChatPanel;

namespace {

constexpr Vec2 PanelViewport{480, 640};
constexpr float GlyphAdvance = 8.0f;

// 코드 포인트마다 고정 폭인 글꼴 대역이다.
class PanelTestShaper final : public ui::TextShaper {
public:
    explicit PanelTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> ShapeStyled(ui::TextLabel& label, StringView resolved,
                             const ui::FontStyle& style) noexcept override {
        return Shape(label, Text::FromValue(resolved), style.size);
    }

    Result<void> Shape(ui::TextLabel& label, const Text& text, float size) noexcept override {
        TextPersistentView view;
        if (auto got = text.TryGetPersistentForm(view); !got) {
            return got;
        }

        Array<rocks::text::TextCluster> clusters(allocator_);
        auto count = view.source.TryCountCodePoints();
        if (!count) {
            return Result<void>::Failure(count.Error());
        }

        for (usize index = 1; index <= count.Value(); ++index) {
            auto offset = view.source.TryByteOffsetOfCodePoint(index);
            if (!offset) {
                return Result<void>::Failure(offset.Error());
            }

            if (auto added =
                    clusters.TryPushBack({.byteEnd = offset.Value(), .advance = GlyphAdvance});
                !added) {
                return added;
            }
        }

        return label.SetShapedText(view.source, clusters.View(), {}, size, false);
    }

private:
    Allocator& allocator_;
};

struct PanelScene {
    ~PanelScene() noexcept {
        app.SetRoot({});
    }

    editor::AgentChatProblem Prepare(StringView, editor::AgentChatCommand& command) noexcept {
        command.acp = true;
        return editor::AgentChatProblem::None;
    }

    bool Make() {
        auto shaper = SharedPtr<PanelTestShaper>::TryMake(allocator, allocator);
        auto root = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!shaper || !root) {
            return false;
        }

        auto made = SharedPtr<AgentChatPanel>::TryMake(allocator, allocator,
                                                       SharedPtr<ui::TextShaper>(shaper.Value()),
                                                       ui::Platform{}, chat, agents);
        if (!made || !made.Value()->Initialize() || !root.Value()->TryAddChild(made.Value())) {
            return false;
        }

        panel = made.Value();
        app.SetTextContextProvider(&texts);
        app.SetClock(clock.Function());
        app.SetRoot(root.Value());
        return Frame();
    }

    // 셸의 한 프레임이다.
    bool Frame() {
        if (agents.Update(nullptr)) {
            chat.Clear();
        }

        chat.Update();
        panel->Refresh();
        clock.Advance(0.1);
        app.BeginFrame();
        return static_cast<bool>(app.UpdatePaintCache(ui::Geometry::Root(PanelViewport, {}), 1));
    }

    bool Hear(StringView line) {
        return link.Say(line) && Frame();
    }

    bool Click(const ui::Element& target) {
        const ui::Geometry& place = target.GetGeometry();
        const Vec2 at = place.render.Apply(place.size * 0.5f);
        return app.RoutePointer({.type = ui::PointerEventType::Down, .position = at}) &&
               app.RoutePointer({.type = ui::PointerEventType::Up, .position = at});
    }

    SourceTextContextProvider texts;
    SystemAllocator allocator;
    ui::ManualClock clock;
    agent_chat_test::FakeLink link{allocator};
    AgentChat chat{allocator, link, AgentChat::Prepare::CreateRaw(this, &PanelScene::Prepare)};
    editor::AgentChatSelection agents{allocator};
    ui::Application app{allocator};
    SharedPtr<AgentChatPanel> panel;
};

} // namespace

TEST(AgentChatPanel_SendsWithEnter) {
    PanelScene scene;
    REQUIRE(scene.Make());
    CHECK(scene.panel->RowCount() == 0);
    ui::EditableText& editor = scene.panel->Input()->Editor();
    REQUIRE(editor.SetText("hello"));
    REQUIRE(scene.app.SetFocus(0, editor));
    CHECK(scene.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift)));
    CHECK(scene.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter)));
    CHECK(scene.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::Enter)));
    CHECK(scene.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift)));
    CHECK(!scene.chat.IsWaiting());

    CHECK(scene.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter)));
    REQUIRE(scene.Frame());
    CHECK(scene.chat.IsWaiting());
    CHECK(editor.GetText().IsEmpty());
    CHECK(scene.panel->RowCount() == 1);
    CHECK(scene.panel->SendButton()->GetText() == "Stop");
    CHECK(scene.panel->StatusText() == "Working…");

    // 준비되기 전에 멈추면 바로 끝난다.
    REQUIRE(scene.Click(*scene.panel->SendButton()));
    REQUIRE(scene.Frame());
    CHECK(!scene.chat.IsWaiting());
    CHECK(scene.panel->SendButton()->GetText() == "Send");
}

TEST(AgentChatPanel_ChoosingAgentStartsNewChat) {
    PanelScene scene;
    REQUIRE(scene.Make());
    CHECK(scene.panel->AgentBox()->SelectedText() == "Claude Code");
    REQUIRE(scene.chat.Send("hello"));
    REQUIRE(scene.Frame());
    CHECK(scene.panel->RowCount() == 1);

    REQUIRE(scene.panel->AgentBox()->Select(1, ui::SelectionCause::Pointer));
    CHECK(scene.panel->NeedsRefresh());
    REQUIRE(scene.Frame());
    CHECK(scene.agents.ChosenIndex() == 1);
    CHECK(scene.panel->AgentBox()->SelectedIndex() == 1);
    CHECK(scene.panel->RowCount() == 0);
    CHECK(!scene.link.running);
    CHECK(!scene.panel->NeedsRefresh());
}

TEST(AgentChatPanel_ShowsPermissionButtons) {
    PanelScene scene;
    REQUIRE(scene.Make());
    REQUIRE(scene.chat.Send("hello"));
    REQUIRE(scene.Hear(R"({"jsonrpc":"2.0","id":1,"result":{"protocolVersion":1}})"));
    REQUIRE(scene.Hear(R"({"jsonrpc":"2.0","id":2,"result":{"sessionId":"s1"}})"));
    CHECK(scene.panel->RequestButtons().IsEmpty());
    REQUIRE(scene.Hear(
        R"({"jsonrpc":"2.0","id":5,"method":"session/request_permission","params":{"toolCall":{"title":"build"},"options":[{"optionId":"y","name":"Allow"},{"optionId":"n","name":"Reject"}]}})"));
    REQUIRE(scene.Frame());
    REQUIRE(scene.panel->RequestButtons().Size() == 2);
    CHECK(scene.panel->RequestButtons()[1]->GetText() == "Reject");
    scene.link.sent.Clear();
    REQUIRE(scene.Click(*scene.panel->RequestButtons()[1]));
    CHECK(scene.link.TookSent("\"optionId\":\"n\""));
    REQUIRE(scene.Frame());
    CHECK(scene.panel->RequestButtons().IsEmpty());
}

} // namespace agent_chat_panel_tests_file
