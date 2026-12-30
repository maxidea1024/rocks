#pragma once

#include <Base/Types.h>

namespace rocks::platform {

// 잠근 끌기의 Raw Input 마우스 표본을 이동량으로 바꾼다(Docs/Design/UiToolkit 23.5절 — UE Windows
// high precision mouse). 상대 표본(마우스)은 그대로, 절대 표본(원격 데스크톱·펜 태블릿)은 직전 절대
// 표본과의 차이다. 잠글 때 Reset한다(첫 절대 표본은 기준만 정한다).
//
// 사용 예(WM_INPUT):
//   float dx = 0, dy = 0;
//   if (delta.Feed(absolute, x, y, dx, dy)) { Push(MouseMoveRelative(anchor, dx, dy)); }
class ROCKS_PLATFORMWINDOW_API RawMouseDelta {
public:
    // 절대 좌표 범위(0..65535)다(Win32 RAWMOUSE MOUSE_MOVE_ABSOLUTE).
    static constexpr int32 AbsoluteRange = 65535;

    void Reset() noexcept;
    // 표본 하나를 넣는다. 낼 이동량이 있으면(0이 아니면) dx·dy에 쓰고 참이다. absolute면 x·y는 화면
    // 픽셀이다(ToScreen으로 바꾼 값).
    bool Feed(bool absolute, float x, float y, float& dx, float& dy) noexcept;

    // 정규 절대 좌표(0..65535)를 화면 픽셀로 바꾼다(origin·extent는 화면이나 가상 데스크톱 사각형).
    static float ToScreen(int32 normalized, int32 origin, int32 extent) noexcept;

private:
    bool hasLast_ = false;
    float lastX_ = 0;
    float lastY_ = 0;
};

} // namespace rocks::platform
