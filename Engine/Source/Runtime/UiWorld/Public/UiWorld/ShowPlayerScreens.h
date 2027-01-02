#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

class GameViewportUi;
class World;

} // namespace rocks

namespace rocks::ui {

// World가 게임 화면에 바로 그리는 것을 플레이어마다 그 시점으로 보인다: 디버그
// 글자(ShowDebugTexts)와 그 위의 PlayerScreenDrawer(Docs/Design/ScreenCanvas 3장). 게임 화면을 가진
// 호스트가 프레임마다 World Tick 뒤, viewport.Record 전에 한 번 부른다. 시점은
// WorldWidgetSubsystem::SetPlayerView로 정한 것이다.
//
// 사용 예:
//   (void)widgets->SetPlayerView(0, view);        // 이 프레임 장면의 시점
//   if (auto shown = ui::ShowPlayerScreens(&world, viewport, shaper, debugFont); !shown) {
//       ... 한 번만 알린다 ...
//   }
//   (void)viewport.Record(window, *buffer);
//
// world가 null이면 모든 화면을 비운다. 시점을 정하지 못한 프레임에도 null을 준다. 시점이 없거나
// 게임 UI를 숨긴(GameViewportUi::SetPlayerUiHidden) 플레이어는 PlayerScreenDrawer를 부르지 않고
// 비운다. 디버그 글자는 숨긴 플레이어에도 남는다.
//
// PlayerScreenDrawer는 게임 코드를 부른다. GameInstance를 빌린 채로 부르지 않는다.
//
// 오류: ShowDebugTexts와 PlayerScreenDrawer의 첫 오류. 하나가 실패해도 나머지는 보인다.
// 스레드: World의 게임 스레드 전용이다.
ROCKS_UIWORLD_API Result<void> ShowPlayerScreens(World* world, GameViewportUi& viewport,
                                                 SharedPtr<TextShaper> shaper,
                                                 const FontStyle& debugFont = {}) noexcept;

} // namespace rocks::ui
