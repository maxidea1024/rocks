#pragma once

#include <Core/Math/IntVector.h>

namespace rocks::platform {

// 모니터의 작업 영역이 size보다 크지 않은 것처럼 창을 놓는다. 작은 화면에서만 나는 문제를 큰 화면의
// 컴퓨터에서 확인하는 시험용이다. 새 창의 크기와 자리, Window::WorkAreaAt(팝업의 자리)이 따른다.
// 왼쪽 위는 모니터의 것 그대로다. 최대화와 전체 화면은 OS가 정하므로 따르지 않는다. (0, 0)이면 다시
// 모니터 그대로다. 창 backend가 없는 플랫폼에서는 하는 일이 없다.
//
// 창을 만드는 스레드에서 첫 창을 만들기 전에 부른다.
//
// 사용 예:
//   platform::SetWorkAreaLimit({1024, 720}); // 1024x768 화면에 작업 표시줄이 있는 때
ROCKS_PLATFORMWINDOW_API void SetWorkAreaLimit(IntVec2 size) noexcept;
ROCKS_PLATFORMWINDOW_API IntVec2 WorkAreaLimit() noexcept;

} // namespace rocks::platform
