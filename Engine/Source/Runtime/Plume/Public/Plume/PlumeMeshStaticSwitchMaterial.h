#pragma once

#include <Material/MaterialBase.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>

namespace rocks {

// Mesh 렌더러의 static bool 머티리얼 바꿈 하나다(UE FNiagaraMeshMICOverride — Docs/Design/Plume/
// 10-Renderers/10.21-Pu7eRenderConnection.ko.md 10.21.6절 PU7e5b). 시스템 쿠킹 처리기만 쿠킹 사본에
// 넣는다(편집 패키지에서는 늘 비어 있다). 실행 중 덮어쓰기를 푼 슬롯 머티리얼이 original이면
// replacement(static switch 값을 구운 파생 instance)로 바꾼다.
//
// 사용 예(쿠킹 처리기가 쿠킹 사본에):
//   PlumeMeshStaticSwitchMaterial& pair = mesh.staticSwitchMaterials[0];
//   // pair.original = 슬롯 머티리얼, pair.replacement = 파생 instance
ROCKS_STRUCT()
struct PlumeMeshStaticSwitchMaterial {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() ObjectRef<MaterialBase> original;
    ROCKS_PROPERTY() ObjectRef<MaterialBase> replacement;
};

} // namespace rocks
