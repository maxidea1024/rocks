#pragma once

#include <Core/Containers/Span.h>
#include <Input/InputEvent.h>

namespace sandbox {

// 게임 스레드에 온 입력 이벤트를 하나씩 로그로 남긴다(`--log-input` — Docs/Design/TouchInput.ko.md
// 4.2절). 창 backend가 만든 값을 기기와 에뮬레이터에서 눈으로 확인하는 시험용이다. 누른 문자도
// 그대로 남으므로 평소에는 켜지 않는다.
class InputEventLog final {
public:
    // 한 프레임에 모은 이벤트를 남긴다. 패드 상태는 폴링마다 오므로 앞과 달라졌을 때만 남긴다.
    void Write(rocks::Span<const rocks::input::InputEvent> events) noexcept;

private:
    void WriteGamepad(const rocks::input::InputEvent& event) noexcept;

    rocks::input::GamepadSnapshot gamepads_[rocks::input::MaxGamepads];
};

} // namespace sandbox
