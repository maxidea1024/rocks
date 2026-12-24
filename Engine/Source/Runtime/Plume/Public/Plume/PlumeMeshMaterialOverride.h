#pragma once

#include <Material/MaterialBase.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Plume/PlumeUserParameterBinding.h>

namespace rocks {

// 메시 렌더러 섹션 머티리얼 덮어쓰기 하나다(UE FNiagaraMeshMaterialOverride — Docs/Design/Plume/
// 10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.2절). userParamBinding에 유효한 User 머티리얼
// 값이 있으면 explicitMaterial보다 먼저 쓴다(PU7d).
//
// 사용 예:
//   PlumeMeshMaterialOverride& slot = meshRenderer->overrideMaterials[0];
//   slot.explicitMaterial = glowMaterial;
ROCKS_STRUCT()
struct PlumeMeshMaterialOverride {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() ObjectRef<MaterialBase> explicitMaterial;
    ROCKS_PROPERTY() PlumeUserParameterBinding userParamBinding;
};

} // namespace rocks
