#pragma once

#include <Gameplay/GameInstance.h>

#include <Core/TypeKey.h>

namespace rocks {

class Engine;

// UI 애니메이션의 Game·GameUndilated 시계를 GameInstance에 잇는다(Docs/Design/UiToolkit/
// 53-Ut6Completion/53.06-Uh2Design.ko.md 53.6.1절 4항 — UE에는 없고 Rocks가 더한 것). 호스트가
// GameInstanceConfig에 넣는다. Initialize가 GameViewportUiSubsystem에 이 GameInstance를 알리고
// Deinitialize가 거둔다. 그 뒤 viewport 창의 WidgetAnimation 중 시계가 Game이면 CurrentWorld의
// 게임 시간(pause·time scale을 따른다)으로, GameUndilated면 pause만 따르는 시간으로 진행한다.
// 이것이 없으면 그 시계의 재생은 NotReady로 시작하지 못한다. viewport Subsystem이 없으면(헤드리스)
// 아무것도 하지 않는다.
//
// 사용 예:
//   const GameInstanceSubsystemType types[] = {
//       MakeSubsystemType<GameInstanceSubsystem, GameUiClock>("GameUiClock")};
//   // GameInstanceConfig::subsystems = types;
//
// 스레드: 엔진 게임 스레드 전용이다.
class ROCKS_UIWORLD_API GameUiClock final : public GameInstanceSubsystem {
public:
    // viewport Subsystem에 이 GameInstance를 알린다. 다른 GameInstance가 이미 알렸으면 알리지 않고
    // Warning이다.
    Result<void> Initialize(GameInstance& instance) noexcept override;
    // 이 GameInstance가 알린 것이면 거둔다.
    void Deinitialize(GameInstance& instance) noexcept override;

private:
    Engine* engine_ = nullptr;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::GameUiClock, ROCKS_UIWORLD_API)
