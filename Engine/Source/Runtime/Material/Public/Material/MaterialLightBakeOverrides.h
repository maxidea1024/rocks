#pragma once

#include <Core/Optional.h>
#include <Meta/Annotations.h>

// 인스턴스의 조명 굽기 설정 override다(Docs/Design/MaterialSystem 4.6.1·19.12절, UE
// FLightmassMaterialInterfaceSettings의 bOverride* 넷 —
// RE/Public/Materials/MaterialInterface.h:144–182). 값이 있으면 부모 값을 덮는다.
// 정적 조명 굽기(Ignis)가 ResolveMaterialLightBakeSettings로 읽는다.
namespace rocks {

ROCKS_STRUCT()
struct MaterialLightBakeOverrides {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "General|Light Bake Settings")
    Optional<bool> castShadowAsMasked;
    ROCKS_PROPERTY(Edit, Category = "General|Light Bake Settings") Optional<float> emissiveBoost;
    ROCKS_PROPERTY(Edit, Category = "General|Light Bake Settings") Optional<float> diffuseBoost;
    ROCKS_PROPERTY(Edit, Category = "General|Light Bake Settings")
    Optional<float> exportResolutionScale;
};

} // namespace rocks
