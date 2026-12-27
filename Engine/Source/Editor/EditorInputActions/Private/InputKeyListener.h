#pragma once

#include <Core/Optional.h>
#include <Input/InputEvent.h>
#include <Input/InputState.h>
#include <Input/InputTypes.h>
#include <InputActions/InputKey.h>
#include <UiCore/Element.h>

namespace rocks::editor {

// 기울기가 이 값을 넘은 패드 축을 키로 받는다(Docs/Design/InputActions 9.5절).
inline constexpr float InputKeyAxisThreshold = 0.5f;

// 들어온 입력이 어느 키인지 정한다(9.5절 "듣기"). 화면을 모르는 계산이다. 언제 듣고 그만두는지는
// 부르는 쪽(InputKeyListenButton)이 정한다.
//
// 사용 예:
//   InputKeyListener listener;
//   listener.Start();
//   if (const auto key = listener.HearKey(event); key.HasValue()) {
//       Use(key.Value());
//   }
class InputKeyListener final {
public:
    // 새로 듣기 시작한다. 패드의 기준 상태를 잊는다.
    void Start() noexcept;

    // 되풀이가 아닌 누름이면 그 키다. Escape와 수정 키도 키다.
    Optional<input::InputKey> HearKey(const input::InputEvent& event) const noexcept;
    // 마우스 누름이면 그 버튼, 휠이면 MouseWheel이다. 터치와 움직임은 받지 않는다.
    Optional<input::InputKey> HearPointer(const ui::PointerEvent& event) const noexcept;
    // 새로 누른 패드 버튼, 없으면 임계를 넘은 축 가운데 가장 많이 기운 것이다. 패드마다 처음 본
    // 상태는 기준이다 — 그때 눌려 있던 버튼은 받지 않고, 기울어 있던 축은 임계 아래로 내려온 뒤부터
    // 받는다. 프레임마다 한 번 부른다.
    Optional<input::InputKey> HearGamepads(const input::InputState& pads) noexcept;

private:
    struct PadBaseline {
        bool seen = false;
        bool armed[input::GamepadAxisCount] = {};
    };

    PadBaseline pads_[input::MaxGamepads];
};

} // namespace rocks::editor
