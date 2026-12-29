#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Input/InputState.h>
#include <Input/MotorValues.h>

namespace rocks::editor {

// 편집기가 게임패드를 읽는 길이다(Docs/Design/InputActions 9.5절). 셸 창은 패드를 폴링하지 않으므로
// 키를 듣거나 진동을 들려 주는 동안만 연다. 한 번에 한 곳만 연다. Poll이 누름을 소비하고 Close가
// 장치를 놓으므로 둘이 나눠 쓰면 서로를 방해한다. 동시에 써야 하는 곳은 접점을 따로 만든다. 시험은
// 이 접점을 대역으로 바꾼다. 게임 스레드 전용이다.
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

    // 패드를 읽기 시작한다. 오류: 다른 곳이 열어 둠 Busy(연 것은 그대로다), 패드 backend가 없는
    // 플랫폼 Unsupported, 시스템 라이브러리가 없음 DependencyFailed, 할당 실패 OutOfMemory(닫힌
    // 채다).
    virtual Result<void> Open() noexcept = 0;
    // 읽기를 끝낸다. 연 곳만 부른다. 닫혀 있으면 아무 일도 없다.
    virtual void Close() noexcept = 0;
    // 지금 상태를 읽는다. 돌려준 상태는 다음 Poll·Close까지 유효하다. 닫혀 있으면 연결된 패드가
    // 없는 상태다.
    virtual const input::InputState& Poll() noexcept = 0;
    // index번 패드의 모터 세기를 정한다. 진동하는 동안은 같은 값이라도 프레임마다 부른다
    // (platform::GamepadBackend::SetMotors와 같은 규칙). 오류: 닫혀 있음 NotReady, 연결되지 않은
    // 패드 NotFound, 진동이 없는 backend Unsupported, 잘못된 번호나 값 InvalidArgument, 장치
    // IoError.
    virtual Result<void> SetMotors(uint32 index, const input::MotorValues& values) noexcept = 0;
};

} // namespace rocks::editor
