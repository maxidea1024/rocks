#pragma once

#include "../Private/GameConsoleHandle.h"
#include "../Private/GameConsoleRoot.h"
#include "../Private/GameConsoleWindow.h"

#include <Base/InitializerList.h>
#include <ConsoleUi/OutputLog.h>
#include <ConsoleUi/Tests/ConsoleTestScene.h>
#include <Core/Move.h>
#include <UiFramework/Controls/SuggestionTextBox.h>
#include <UiFramework/Tests/RichTextTestSupport.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/Tests/RecordingViewportHost.h>

// 콘솔 창 시험의 공용 지지대다(GameConsoleTests, GameConsoleWindowTests).
namespace rocks::game_console_test {

inline constexpr uint32 ViewportWidth = 640;
inline constexpr uint32 ViewportHeight = 400;
inline constexpr usize LogCapacity = 16;

// 플레이어가 없는 게임 화면과 콘솔이 쓸 로그, 셰이퍼다.
struct ConsoleViewport {
    explicit ConsoleViewport(float scale = 1.0f) noexcept : viewport(allocator, host) {
        auto madeShaper = SharedPtr<ui::RichTestShaper>::TryMake(allocator, allocator);
        auto madeLog = RingLogSink::Create(allocator, LogCapacity);
        REQUIRE(madeShaper && madeLog);
        shaper = madeShaper.Value();
        log = madeLog.Value();
        REQUIRE(viewport.Create() && viewport.Resize(ViewportWidth, ViewportHeight, scale));
    }

    GameConsoleDesc Desc(config::ConfigContext& settings) const noexcept {
        return {.settings = &settings, .log = log, .shaper = shaper};
    }

    bool Frame() noexcept {
        viewport.BeginFrame();
        const Vec2 size(static_cast<float>(ViewportWidth), static_cast<float>(ViewportHeight));
        return viewport.App().UpdatePaintCache(ui::Geometry::Root(size, {}), 1.0f).IsOk();
    }

    // 층이 열린 동안의 사건이다. 플레이어가 없어도 층이 받는다.
    bool Route(const input::InputEvent& event) noexcept {
        const auto routed = viewport.RouteInput({}, event);
        return routed && routed.Value() == InputRoute::ToUi && Frame();
    }

    bool Press(input::Key key) noexcept {
        return Route(input::InputEvent::KeyDown(key)) && Route(input::InputEvent::KeyUp(key));
    }

    bool Type(StringView ascii) noexcept {
        for (usize index = 0; index < ascii.ByteCount(); ++index) {
            const auto letter = static_cast<uint32>(ascii.Data()[index]);
            if (!Route(input::InputEvent::Text(letter))) {
                return false;
            }
        }

        return true;
    }

    SystemAllocator allocator;
    RecordingViewportHost host;
    GameViewportUi viewport;
    SharedPtr<ui::RichTestShaper> shaper;
    SharedPtr<RingLogSink> log;
};

} // namespace rocks::game_console_test
