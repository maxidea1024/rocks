#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// User 매개변수 하나를 가리키는 binding이다(UE FNiagaraUserParameterBinding — Docs/Design/Plume/
// 10-Renderers/10.12-Pu6SpriteRenderer.ko.md 10.12.2절). name은 "User." 이름공간 이름이고 비면
// 묶지 않음이다. 타입은 쓰는 자리가 정한다(렌더러 머티리얼이면 등록표 "material" 객체 타입).
ROCKS_STRUCT()
struct PlumeUserParameterBinding {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Name name;
};

} // namespace rocks
