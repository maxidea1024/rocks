#pragma once

#include <Base/Types.h>

namespace rocks {

// 포트 함수 호출 노드 하나의 판 올림 결과다(PlumeUpgradePortCalls —
// Docs/Design/Plume/09-DataPorts/09.7-Pu8aPortFoundation.ko.md 9.7.4절).
// - Upgraded: 서술 판으로 올렸다(핀·판·specifier를 다시 씀).
// - AlreadyCurrent: 노드 판이 서술 판과 같다.
// - NoUpgrade: 노드 판이 낮은데 서술 upgrade가 없거나 그 판을 올리지 못했다(진단
//   PortFunctionVersionMismatch — 노드는 그대로, PU8b 컴파일은 Error).
// - Newer: 노드 판이 서술보다 높다(새 자산을 옛 엔진에서 엶 — 진단 PortFunctionVersionNewer, 노드는
//   그대로, 컴파일은 Error).
enum class PlumePortUpgradeResult : uint8 {
    Upgraded,
    AlreadyCurrent,
    NoUpgrade,
    Newer,
};

} // namespace rocks
