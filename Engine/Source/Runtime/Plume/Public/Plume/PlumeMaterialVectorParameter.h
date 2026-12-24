#pragma once

#include <Core/Math/Color.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 렌더러가 머티리얼 vector 매개변수에 넣는 고정 값이다(UE FNiagaraRendererMaterialVectorParameter
// — Docs/Design/Plume/10-Renderers/10.12-Pu6SpriteRenderer.ko.md 10.12.2절). 기본은 UE
// FLinearColor::Black(알파 1)이다.
ROCKS_STRUCT()
struct PlumeMaterialVectorParameter {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Name materialParameterName;
    ROCKS_PROPERTY() LinearColor value = LinearColor::Black();
};

} // namespace rocks
