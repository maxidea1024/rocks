#pragma once

#include <Core/Result.h>
#include <PlatformWindow/Window.h>

namespace rocks::platform::testing {

// OS 파일 드롭 대상 왕복 결과다(Docs/Design/UiToolkit 36.9절). 각 값은 OS 대상이 돌려준 효과다.
struct OsFileDropProbeResult {
    // 처리기가 거부한 점에서 Enter의 효과가 없음(DROPEFFECT_NONE)이었는지다.
    bool rejectedOutside = false;
    // 처리기가 받는 점으로 옮긴 Over의 효과가 복사였는지다.
    bool acceptedInside = false;
    // Drop의 효과가 복사였는지다(Drop 입력 효과는 비워서 준다 — 세션이 마지막 허용 효과를 쓴다).
    bool droppedCopy = false;
};

// 창에 등록된 실제 OS 파일 드롭 대상을 가짜 원본 데이터(파일 하나 — probePath, UTF-16)로 부른다:
// outside 점에서 Enter, inside 점으로 Over, inside에서 Drop. 처리기는 호출자가 먼저 건다
// (SetOsFileDragHandler). 점은 창 클라이언트 픽셀이다. 오류: 드롭 대상이 없는 플랫폼은
// Unsupported, 창에 대상이 등록되지 않았으면 NotFound, 가짜 데이터·좌표 변환·OS 호출 실패는
// DependencyFailed다.
//
// 사용 예:
//   (void)window.SetOsFileDragHandler(handler);
//   auto probed = ProbeOsFileDropTarget(window, {10, 20}, {120, 20}, u"C:\\Samples\\a.png");
ROCKS_PLATFORMWINDOWTESTFIXTURES_API Result<OsFileDropProbeResult>
ProbeOsFileDropTarget(Window& window, IntVec2 outside, IntVec2 inside,
                      const char16_t* probePath) noexcept;

} // namespace rocks::platform::testing
