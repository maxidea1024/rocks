#pragma once

#include <Object/ObjectHandle.h>

namespace rocks {

// 실행 설정이 복사한 static bool 머티리얼 바꿈 하나다(PlumeMeshStaticSwitchMaterial 사본 —
// Docs/Design/Plume/10-Renderers/10.21-Pu7eRenderConnection.ko.md 10.21.6절 PU7e5b).
// PlumeResolveMeshEntries가 덮어쓰기 뒤 슬롯 머티리얼이 original이면 replacement로 바꾼다.
//
// 사용 예:
//   for (const PlumeMeshMaterialSwap& swap : settings.staticSwitchMaterials) { ... }
struct PlumeMeshMaterialSwap {
    ObjectHandle original{};
    ObjectHandle replacement{};
};

} // namespace rocks
