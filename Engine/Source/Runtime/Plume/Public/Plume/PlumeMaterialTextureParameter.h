#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Texture/Texture.h>

namespace rocks {

// 렌더러가 머티리얼 texture 매개변수에 넣는 텍스처다(UE FNiagaraRendererMaterialTextureParameter
// — Docs/Design/Plume/10-Renderers/10.12-Pu6SpriteRenderer.ko.md 10.12.2절).
ROCKS_STRUCT()
struct PlumeMaterialTextureParameter {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Name materialParameterName;
    ROCKS_PROPERTY() ObjectRef<Texture> texture;
};

} // namespace rocks
