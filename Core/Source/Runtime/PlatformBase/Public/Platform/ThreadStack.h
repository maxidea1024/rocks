#pragma once

#include <Base/Types.h>

namespace rocks::platform {

// 스레드가 서 있는 호출 위치 하나다. 심볼을 읽지 않으므로 Release에서도 쓸 수 있다. 함수 이름은 그
// 모듈의 심볼 파일로 찾는다.
struct ThreadStackFrame {
    static constexpr usize MaxModuleBytes = 63;

    // 코드가 든 모듈의 파일 이름이다(UTF-8, 예: "d3d12.dll"). 모듈 밖의 코드면 비어 있다. 길면
    // 문자 경계에서 자른다.
    char module[MaxModuleBytes + 1] = {};
    // 모듈의 시작에서 잰 거리(byte)다. 모듈 밖이면 주소다.
    uint64 offset = 0;
};

// 한 번에 되짚는 호출 수의 상한이다.
inline constexpr usize MaxThreadStackFrames = 64;

// 이 프로세스의 스레드 하나가 지금 서 있는 호출 위치를 안쪽(지금 실행하는 함수)부터 frames에 채우고
// 수를 돌려준다. 멈춘 스레드가 어디서 기다리는지 로그에 남길 때 쓴다. 그 스레드를 잠깐 세우므로
// 프레임마다 부르지 않는다.
//
// threadId는 그 스레드에서 읽은 CurrentThreadId()다. 부르는 스레드 자신도 된다. 끝난 스레드, 없는
// 번호, frames가 null이거나 capacity가 0, 아직 지원하지 않는 플랫폼(POSIX)은 0이다. capacity는
// MaxThreadStackFrames를 넘어도 그만큼만 채운다. 어느 스레드에서나 부를 수 있고, 여러 스레드가
// 부르면 차례로 한다.
//
// 그 스레드가 커널이나 드라이버 안에 서 있으면 거기서 나올 때까지 이 호출도 기다릴 수 있다. 멈추면
// 안 되는 스레드(창을 가진 스레드 등)는 직접 부르지 말고 다른 스레드에 맡긴다(RenderLane이 그렇게
// 한다).
//
// 사용 예:
//   ThreadStackFrame frames[16];
//   const usize count = CaptureThreadStack(renderThread, frames, 16);
//   for (usize index = 0; index < count; ++index) { /* frames[index].module, .offset */ }
ROCKS_PLATFORMBASE_API usize CaptureThreadStack(uint64 threadId, ThreadStackFrame* frames,
                                                usize capacity) noexcept;

} // namespace rocks::platform
