#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/StructRefArray.h>
#include <Plume/PlumeMaterialAttributeBinding.h>
#include <Plume/PlumeMaterialScalarParameter.h>
#include <Plume/PlumeMaterialStaticBoolParameter.h>
#include <Plume/PlumeMaterialTextureParameter.h>
#include <Plume/PlumeMaterialVectorParameter.h>

namespace rocks {

// 렌더러의 머티리얼 매개변수 묶음이다(UE FNiagaraRendererMaterialParameters — Docs/Design/Plume/
// 10-Renderers.ko.md 10.8절). 동적 머티리얼 인스턴스 대신 묶음 덮어쓰기로 넘긴다(PU6c — FUD32).
ROCKS_STRUCT()
struct PlumeRendererMaterialParameters {
    ROCKS_GENERATED_BODY()

    explicit PlumeRendererMaterialParameters(Allocator& allocator) noexcept
        : attributeBindings(allocator), scalarParameters(allocator), vectorParameters(allocator),
          textureParameters(allocator), staticBoolParameters(allocator) {
    }

    ROCKS_PROPERTY() Array<PlumeMaterialAttributeBinding> attributeBindings;
    ROCKS_PROPERTY() Array<PlumeMaterialScalarParameter> scalarParameters;
    ROCKS_PROPERTY() Array<PlumeMaterialVectorParameter> vectorParameters;
    ROCKS_PROPERTY() StructRefArray<PlumeMaterialTextureParameter> textureParameters;
    ROCKS_PROPERTY() Array<PlumeMaterialStaticBoolParameter> staticBoolParameters;
};

} // namespace rocks
