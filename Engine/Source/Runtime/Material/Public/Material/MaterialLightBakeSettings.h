#pragma once

#include <Meta/Annotations.h>

// 머티리얼의 조명 굽기 설정이다(Docs/Design/MaterialSystem 19.12절, UE
// FLightmassMaterialInterfaceSettings).
// 정적 조명 굽기(Ignis)가 ResolveMaterialLightBakeSettings로 읽는다. 기본값은 UE와 같다.
namespace rocks {

ROCKS_STRUCT()
struct MaterialLightBakeSettings {
    ROCKS_GENERATED_BODY()

    // 그림자를 Masked처럼 굽는다(UE bCastShadowAsMasked).
    ROCKS_PROPERTY(Edit, Category = "Material") bool castShadowAsMasked = false;
    ROCKS_PROPERTY() float emissiveBoost = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Material") float diffuseBoost = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Material") float exportResolutionScale = 1.0f;
};

} // namespace rocks
