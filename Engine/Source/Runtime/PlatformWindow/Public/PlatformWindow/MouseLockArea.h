#pragma once

#include <Base/Types.h>
#include <Core/Math/Rect.h>

// 커서를 가둘 client 사각형을 정하는 판정이다(Docs/Design/UiToolkit 51.5절 "창 안 viewport" — UE
// LockMouseToWidget이 Widget 사각형에 가둔다). 창 backend가 잠금을 걸 때 부른다. 플랫폼 헤더 없이
// 값만 다뤄 EngineTests로 시험한다.
//
// 사용 예(Win64 ClipCursor 직전):
//   const IntRect clip = MouseLockClip(clientWidth, clientHeight, lockArea);
//   if (!clip.IsEmpty()) { /* clip을 화면 좌표로 바꿔 ClipCursor */ }
namespace rocks::platform {

// area가 비었으면 client 전체([0, width) × [0, height)), 아니면 area를 client로 자른 사각형을
// 돌려준다. 겹치는 부분이 없거나 client 크기가 0이면 빈 사각형이다(호출자는 가두지 않고 알린다).
// 창 backend와 시험(MouseLockAreaTests)이 쓴다.
ROCKS_PLATFORMWINDOW_API IntRect MouseLockClip(int32 clientWidth, int32 clientHeight,
                                               const IntRect& area) noexcept;

} // namespace rocks::platform
