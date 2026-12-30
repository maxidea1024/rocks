#pragma once

#include <Base/Guid.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

// Static Switch Parameter 노드의 속성이다(Docs/Design/MaterialSystem 19.6·19.13절, UE
// UMaterialExpressionStaticSwitchParameter —
// RE/Public/Materials/MaterialExpressionStaticSwitchParameter.h). 이름·기본값은 UE와 같다(b 접두를
// 떼고 camelCase).
namespace rocks::material {

ROCKS_STRUCT()
struct StaticSwitchParameterProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Parameter") Name parameterName;
    ROCKS_PROPERTY() Guid parameterId {};
    // 함수 안에서 호출 위치마다가 아니라 전역 scope 하나다(Docs/Design/MaterialSystem 9.2절 MD5
    // "공유" 표시 — 6.12절 MS2e2).
    ROCKS_PROPERTY(Edit, Category = "Parameter",
                   Help = "Shares one value across all call sites of the containing function.")
    bool shared = false;
    ROCKS_PROPERTY(Edit, Category = "Parameter") Name group;
    ROCKS_PROPERTY(Edit, Category = "Parameter") int32 sortPriority = 32;
    ROCKS_PROPERTY(Edit, Category = "Static Bool Parameter") bool defaultValue {};
};

} // namespace rocks::material
