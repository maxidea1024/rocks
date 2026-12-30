#pragma once

#include <ToolElements/Editing/ElementInput.h>
#include <ToolElements/Time/TimeScale.h>

namespace rocks::ui {

// 시간 눈금과 트랙이 함께 쓰는 이동·확대 조작이다(Docs/Design/UiToolkit 53.12.8절 — UE
// FSequencerTimeSliderController). 오른쪽을 누르고 끌면 이동, Shift+Alt면 누른 자리를 중심으로
// 확대다. Ctrl+휠은 확대, Shift+휠은 이동이다.
class TimeNavigation {
public:
    // 처리했으면 참이다. 수정 키가 없는 휠은 처리하지 않는다.
    static bool Wheel(TimeScale& scale, float x, float width, float wheel,
                      const ModifierKeys& keys) noexcept;

    void Press(float x) noexcept;
    bool IsPressed() const noexcept;
    void Move(TimeScale& scale, float x, float width, const ModifierKeys& keys) noexcept;
    // 단추를 놓았다. 끌지 않은 클릭이었으면 참이다.
    bool Release() noexcept;
    void Cancel() noexcept;

private:
    bool pressed_ = false;
    bool dragged_ = false;
    float pressX_ = 0;
    float lastX_ = 0;
};

} // namespace rocks::ui
