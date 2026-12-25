#pragma once

#include <Object/ObjectHandle.h>

namespace rocks {

// 메시 머티리얼 슬롯 하나다(PlumeMeshRenderInfo.slots — Docs/Design/Plume/10-Renderers/
// 10.17-Pu7dMeshPrep.ko.md 10.17.6절, UE NMRP:322–350).
// - used: 어떤 LOD의 어떤 섹션이 이 번호를 쓰는가.
// - material: 메시 슬롯 머티리얼이다. 비면 기본 Surface 머티리얼이다(PU7e가 바꾼다).
//
// 사용 예:
//   for (const PlumeMeshSlotMaterial& slot : info.slots) { if (slot.used) { use(slot.material); } }
//
// 수명: 값 타입이다.
struct PlumeMeshSlotMaterial {
    bool used = false;
    ObjectHandle material{};
};

} // namespace rocks
