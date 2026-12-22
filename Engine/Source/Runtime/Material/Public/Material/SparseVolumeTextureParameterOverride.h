#pragma once

#include <MaterialSchema/ParameterKey.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Texture/SparseVolumeTexture.h>

// sparse volume texture 파라미터 override다(Docs/Design/MaterialSystem 6.14절 3항, UE
// FSparseVolumeTextureParameterValue — MI:1171). 값은 ObjectRef<SparseVolumeTexture> 멤버라 패키지
// 사이 Hard 간선 관찰 대상이다(TextureParameterOverride와 같은 까닭으로 이 모듈에 둔다). null 값은
// override가 아니다(UE IsValidParameterValue — 부모 값으로 내려간다).
//
// 사용 예:
//   auto& overrides = instance->sparseVolumeTextureOverrides;
//   auto at = registry.AddElement(access, instanceHandle, overrides);
//   // overrides[at.Value()].key에 파라미터 키를 채운다.
//   registry.SetElementReference(access, instanceHandle, overrides, at.Value(),
//                                overrides[at.Value()].value, smoke);
namespace rocks {

ROCKS_STRUCT()
struct SparseVolumeTextureParameterOverride {
    ROCKS_GENERATED_BODY()

    explicit SparseVolumeTextureParameterOverride(Allocator& allocator) noexcept : key(allocator) {
    }

    ROCKS_PROPERTY() material::ParameterKey key;
    ROCKS_PROPERTY() ObjectRef<SparseVolumeTexture> value;
};

} // namespace rocks
