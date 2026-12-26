#pragma once

#include <Core/Math/Vector2.h>
#include <Gameplay/PlayerSceneView.h>

namespace rocks::ui {

// 한 플레이어의 이번 프레임 시점과 마우스 자리다(Docs/Design/UiToolkit 53.11.4절 1항). 호스트가 그
// 플레이어의 장면을 그린 값과 같게 준다.
//
// 사용 예:
//   WorldWidgetPlayerView view;
//   view.viewProjection = camera.viewProjection;
//   view.origin = camera.location;
//   view.rectSize = {1920, 1080};
//   (void)world.GetSubsystem<WorldWidgetSubsystem>()->SetPlayerView(0, view);
struct WorldWidgetPlayerView : PlayerSceneView {
    // 이 플레이어의 마우스 자리다(rectMin과 같은 좌표). 마우스가 없거나 화면 밖이면 hasPointer가
    // 거짓이다.
    Vec2 pointer{};
    bool hasPointer = false;
};

} // namespace rocks::ui
