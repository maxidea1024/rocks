#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 렌더러가 머티리얼 scalar 매개변수에 넣는 고정 값이다(UE FNiagaraRendererMaterialScalarParameter
// — Docs/Design/Plume/10-Renderers/10.12-Pu6SpriteRenderer.ko.md 10.12.2절).
ROCKS_STRUCT()
struct PlumeMaterialScalarParameter {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Name materialParameterName;
    ROCKS_PROPERTY() float value = 0.0f;
};

} // namespace rocks
