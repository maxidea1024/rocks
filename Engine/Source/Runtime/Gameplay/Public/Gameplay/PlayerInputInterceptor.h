#pragma once

namespace rocks {

class PlayerController;

namespace input {
class InputState;
} // namespace input

// 플레이어의 입력을 게임보다 먼저 보는 쪽이다(Docs/Design/GameplayDebugger 3.4절).
// PlayerController::AddInputInterceptor로 더한다. 제스처와 입력 액션을 평가하기 전에, World가 멈춰
// 있어도 프레임마다 불린다.
//
// 사용 예:
//   void OnPlayerInput(PlayerController&, input::InputState& input) noexcept override {
//       if (input.WasPressed(input::Key::F9)) { Toggle(); }
//       input.Hide(input::Key::F9);   // 게임에는 보이지 않는다
//   }
class PlayerInputInterceptor {
public:
    // input은 이 PlayerController의 사본이다. 쓴 키는 input.Hide로 숨긴다. 이 안에서 가로채는 쪽을
    // 더하거나 뺄 수 없다.
    virtual void OnPlayerInput(PlayerController& player, input::InputState& input) noexcept = 0;

protected:
    // 소유자가 지운다.
    ~PlayerInputInterceptor() = default;
};

} // namespace rocks
