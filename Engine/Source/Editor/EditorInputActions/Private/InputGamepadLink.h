#pragma once

#include <Core/Result.h>
#include <Input/InputState.h>

namespace rocks::editor {

// 편집기가 게임패드를 읽는 길이다(Docs/Design/InputActions 9.5절). 셸 창은 패드를 폴링하지 않으므로
// 키를 듣는 동안만 연다. 시험은 이 접점을 대역으로 바꾼다. 게임 스레드 전용이다.
//
// 사용 예:
//   if (link.Open()) {
//       const input::InputState& pads = link.Poll();   // 프레임마다 한 번
//       ...
//       link.Close();
//   }
class InputGamepadLink {
public:
    virtual ~InputGamepadLink() = default;

    // 패드를 읽기 시작한다. 이미 열려 있으면 그대로 성공이다. 오류: 패드 backend가 없는 플랫폼
    // Unsupported, 시스템 라이브러리가 없음 DependencyFailed, 할당 실패 OutOfMemory(닫힌 채다).
    virtual Result<void> Open() noexcept = 0;
    // 읽기를 끝낸다. 닫혀 있으면 아무 일도 없다.
    virtual void Close() noexcept = 0;
    // 지금 상태를 읽는다. 돌려준 상태는 다음 Poll·Close까지 유효하다. 닫혀 있으면 연결된 패드가
    // 없는 상태다.
    virtual const input::InputState& Poll() noexcept = 0;
};

} // namespace rocks::editor
