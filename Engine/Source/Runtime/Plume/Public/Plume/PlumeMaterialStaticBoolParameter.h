#pragma once

#include <Core/Optional.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 머티리얼 static bool 매개변수를 Plume static 값에 묶는다(UE
// FNiagaraRendererMaterialStaticBoolParameter — Docs/Design/Plume/10-Renderers.ko.md 10.8절).
// staticValue는 쿠킹이 Plume static 값으로 채운다(PU6d — 실행 중에는 바꾸지 않는다).
ROCKS_STRUCT()
struct PlumeMaterialStaticBoolParameter {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Name materialParameterName;
    ROCKS_PROPERTY() Name staticVariableName;
    ROCKS_PROPERTY() Optional<bool> staticValue;
};

} // namespace rocks
