#pragma once

#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>
#include <Object/ObjectHandle.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiWorld/WorldWidgetPlayerView.h>

namespace rocks {

class GameViewportUi;

} // namespace rocks

namespace rocks::ui {

// PlayerScreenDrawer가 플레이어 하나의 화면을 그릴 때 받는 값이다(Docs/Design/ScreenCanvas 3장).
// 시점은 사본이다. 그리는 동안 게임 코드가 시점이나 플레이어를 바꿔도 이 값은 그대로다.
struct ScreenDrawContext {
    GameViewportUi& viewport;
    // 플레이어와 그 layer 번호다. 번호는 플레이어가 빠지면 당겨진다.
    ObjectHandle player;
    uint32 playerIndex = 0;
    WorldWidgetPlayerView view;
    // 글꼴 서비스다. 아직 없으면 null이다.
    SharedPtr<TextShaper> shaper;
};

} // namespace rocks::ui
