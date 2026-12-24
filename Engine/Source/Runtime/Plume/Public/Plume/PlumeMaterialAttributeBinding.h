#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks {

// 머티리얼 매개변수 하나를 Plume 값에 묶는다(UE FNiagaraMaterialAttributeBinding — Docs/Design/
// Plume/10-Renderers/10.12-Pu6SpriteRenderer.ko.md 10.12.2절).
// - materialParameterName: 머티리얼 매개변수 이름.
// - variableName·variableType: Plume 값의 완전한 이름(예: "Particles.Color", 이미터 값은
//   "Emitter.X")과 타입 등록표 이름. 렌더러 binding처럼 String이다(PUD205).
// - childVariableName: 데이터 포트 출력 같은 하위 값 이름(UE NiagaraChildVariable, 비면 없음).
ROCKS_STRUCT()
struct PlumeMaterialAttributeBinding {
    ROCKS_GENERATED_BODY()

    explicit PlumeMaterialAttributeBinding(Allocator& allocator) noexcept
        : variableName(allocator), variableType(allocator), childVariableName(allocator) {
    }

    ROCKS_PROPERTY() Name materialParameterName;
    ROCKS_PROPERTY() String variableName;
    ROCKS_PROPERTY() String variableType;
    ROCKS_PROPERTY() String childVariableName;
};

} // namespace rocks
