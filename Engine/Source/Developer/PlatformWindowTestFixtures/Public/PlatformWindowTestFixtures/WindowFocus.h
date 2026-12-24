#pragma once

#include <Core/Result.h>
#include <PlatformWindow/Window.h>

namespace rocks::platform::testing {

// 숨긴 시험 창에 키보드 초점을 준다. 창을 보이거나 다른 앱의 창을 뒤로 보내지 않으므로 화면을 쓰는
// 사람을 방해하지 않는다. 창 소유 스레드에서 부르며, 돌아오면 Window::HasFocus가 참이다.
// 오류: OS가 초점을 주지 않으면 DependencyFailed, 이 함수가 없는 플랫폼은 Unsupported다.
//
// 사용 예:
//   if (auto focused = GiveWindowFocus(*window); !focused) { return focused; }
ROCKS_PLATFORMWINDOWTESTFIXTURES_API Result<void> GiveWindowFocus(Window& window) noexcept;

} // namespace rocks::platform::testing
