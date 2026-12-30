#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>

// 모니터의 표시 모드와, 고른 모드로 바꿔야 하는지의 판정이다(Docs/Design/UiToolkit 19.2절 "창
// 모드"). 플랫폼 헤더 없이 값만 다뤄 EngineTests로 시험한다.
//
// 사용 예(창 backend):
//   if (IsDisplayReady(wanted, now, chosen)) { return; } // OS에 바꾸라고 하지 않는다
namespace rocks::platform {

struct DisplayMode {
    IntVec2 size;
    uint32 bitsPerPixel = 0;
    // Hz다. 0과 1은 정해 두지 않았다는 뜻이다(Windows "하드웨어 기본값").
    uint32 rate = 0;
};

// 두 모드의 해상도와 색 깊이가 같은지다.
ROCKS_PLATFORMWINDOW_API bool IsSameDisplaySize(const DisplayMode& left,
                                                const DisplayMode& right) noexcept;

// 모니터의 지금 모드 now를 그대로 쓰면 되는지다. wanted는 바꾸려는 모드, chosen은 사용자가 OS에
// 정해 둔 모드다. 사용자의 해상도이고 주사율을 정해 두지 않았으면 지금 주사율이 사용자의 것이다.
// 59.94 Hz 같은 주사율을 OS가 59와 60으로 섞어 알리므로 1 Hz 차이는 같게 본다.
ROCKS_PLATFORMWINDOW_API bool IsDisplayReady(const DisplayMode& wanted, const DisplayMode& now,
                                             const DisplayMode& chosen) noexcept;

} // namespace rocks::platform
