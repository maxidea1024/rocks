#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// 검증 규칙의 기반 struct다(Docs/Design/Plume/18-EditorTools.ko.md 18.9절, UE
// UNiagaraValidationRule). 규칙 종류(UE 26종 + Plume 추가)는 이 struct를 파생한 struct로 PU23에서
// 더한다. 규칙 집합은 InstancedStruct<PlumeValidationRule>로 담는다.
ROCKS_STRUCT()
struct PlumeValidationRule {
    ROCKS_GENERATED_BODY()

    // 끈 규칙은 실행하지 않는다.
    ROCKS_PROPERTY() bool enabled = true;
};

} // namespace rocks
