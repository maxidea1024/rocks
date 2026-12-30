#pragma once

#include <Core/Optional.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Input/InputEvent.h>

namespace rocks {

// 게임 화면 전체의 크기와 마우스 커서다(UE UGameViewportClient의 GetViewportSize·GetMousePosition —
// Docs/Design/EngineRuntime 20.5절). 화면을 나눠도 하나다. 호스트가 프레임마다
// GameInstance::SetGameScreen으로 넣고, 게임은
// PlayerController::GetViewportSize·GetMousePosition으로 읽는다.
//
// 사용 예(호스트, 프레임 시작 — 게임 UI가 입력을 거르기 전):
//   screen.size = IntVec2(1920, 1080);
//   screen.TrackMouse(queue.Events());
//   (void)instance.SetGameScreen(screen);
struct ROCKS_GAMEPLAY_API GameScreenState {
    // pixel 크기다. (0, 0)은 화면이 없다는 뜻이다.
    IntVec2 size;
    // 커서 자리다(화면 왼쪽 위가 (0, 0)인 pixel). 커서가 화면을 벗어났거나 아직 모르면 비어 있다.
    Optional<Vec2> mousePosition;

    // 창 이벤트로 커서 자리를 따라간다. 게임 UI가 거르기 전의 이벤트를 준다. 거른 뒤의 것을 주면
    // 메뉴가 열린 동안 옛 자리에 머문다. 이동과 자리가 있는 단추·휠은 자리를 옮기고, MouseLeave는
    // 비운다. 터치와 유한하지 않은 자리는 보지 않는다.
    void TrackMouse(Span<const input::InputEvent> events) noexcept;
    void TrackMouse(const input::InputEvent& event) noexcept {
        TrackMouse(Span<const input::InputEvent>(&event, 1));
    }
};

} // namespace rocks
