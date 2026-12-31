#pragma once

#include <Core/Memory/Allocator.h>

namespace sandbox {

// 실제 창의 텍스트 입력을 확인한다(Docs/Design/UiToolkit 19.2절). 숨긴 창에 입력기 글자를 보내고,
// 그 글자를 받은 처리기가 초점을 다른 문맥으로 옮긴다. 창의 텍스트 함수가 처리기 안에서 다시 불려도
// 멈추지 않고, 뒤에 온 글자가 새 문맥에 들어가야 한다. 입력기를 흉내 낼 수 있는 macOS에서만 돌고 그
// 밖에는 NOT RUN이다. 실패 수를 돌려준다(진단은 stdout).
//
// 시험 전용 모듈(PlatformWindowTestFixtures)을 쓰므로 게임 타깃인 Sandbox에는 없다. 구현은
// WindowTests 폴더에 있고 SANDBOX_WINDOW_TEST_FIXTURES가 1인 SandboxSource만 짓는다. CI는
// SandboxSource를 돌리지 않는다.
rocks::uint32 RunWindowTextInputChecks(rocks::Allocator& allocator) noexcept;

} // namespace sandbox
