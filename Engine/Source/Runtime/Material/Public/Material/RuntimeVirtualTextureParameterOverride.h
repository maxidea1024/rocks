#pragma once

#include <MaterialSchema/ParameterKey.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.h>

// 런타임 가상 텍스처 파라미터 override다(Docs/Design/VirtualTexture 7.5절, UE
// FRuntimeVirtualTextureParameterValue). null 값은 override가 아니다(부모의 값으로 내려간다).
// 내용의 종류가 파라미터의 기본 에셋과 다른 값도 쓰지 않는다: 번역된 식이 기본 에셋의 채널 배치로
// 읽는다.
//
// 사용 예:
//   auto& overrides = instance->virtualTextureOverrides;
//   auto at = registry.AddElement(access, instanceHandle, overrides);
//   // overrides[at.Value()].key에 파라미터 키를 채운다.
//   registry.SetElementReference(access, instanceHandle, overrides, at.Value(),
//                                overrides[at.Value()].value, ground);
namespace rocks {

ROCKS_STRUCT()
struct RuntimeVirtualTextureParameterOverride {
    ROCKS_GENERATED_BODY()

    explicit RuntimeVirtualTextureParameterOverride(Allocator& allocator) noexcept
        : key(allocator) {
    }

    ROCKS_PROPERTY() material::ParameterKey key;
    ROCKS_PROPERTY() ObjectRef<RuntimeVirtualTexture> value;
};

} // namespace rocks
