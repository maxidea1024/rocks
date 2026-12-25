#pragma once

#include <Base/Types.h>

namespace rocks {

// Mesh 렌더러의 입자가 아닌 보이기 tag·메시 번호 binding 값으로 한 이번 프레임 판정이다(소스
// 모드와 상관없음 — UE EmitterRendererVisTagOffset·EmitterMeshIndexOffset, PlumeMeshEmitterFilter —
// Docs/Design/Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md 10.17.6절).
// - visible: 보이기 tag가 rendererVisibility와 맞는가(binding이 없으면 참).
// - meshIndex: 그릴 원소 번호(PlumeMeshEntry.sourceIndex와 비교)다. −1이면 모든 메시다.
//
// 사용 예:
//   const PlumeMeshEmitterFilterResult filter = PlumeMeshEmitterFilter(settings, layout, values);
//   if (filter.visible) { /* meshIndex가 −1이거나 sourceIndex와 같은 원소만 그린다 */ }
//
// 수명: 값 타입이다.
struct PlumeMeshEmitterFilterResult {
    bool visible = true;
    int32 meshIndex = -1;
};

} // namespace rocks
