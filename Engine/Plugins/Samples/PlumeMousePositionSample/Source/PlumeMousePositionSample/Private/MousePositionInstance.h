#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>

namespace rocks {

// MousePositionPort 인스턴스 데이터다(Docs/Design/Plume/09-DataPorts/
// 09.23-Pu8hExternalPortAndIssues.ko.md 9.23.4절 — UE FNDIMousePositionInstanceData). tick마다 둘
// 다 0에서 시작해 첫 로컬 PlayerController 값으로 채운다(UE는 ScreenSize를 다시 0으로 두지 않는다 —
// PUD415).
// - mouse: 커서 픽셀(화면 왼쪽 위가 (0, 0)).
// - viewportSize: 게임 화면 전체 픽셀 크기(없으면 0).
struct MousePositionInstance {
    Vec2 mouse;
    IntVec2 viewportSize;
};

} // namespace rocks
