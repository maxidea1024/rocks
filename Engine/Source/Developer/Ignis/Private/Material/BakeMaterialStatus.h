#pragma once

#include <Base/Types.h>

// 머티리얼 값의 굽기 평가 상태다(Docs/Design/Ignis 6.5절·14.9.1절 "연산 상태 검사").
namespace rocks::bake_material {

enum class BakeMaterialStatus : uint8 {
    // 런타임 렌더와 같은 값을 낸다.
    Exact = 0,
    // UE 내보내기 상수 등 정해진 근삿값이다(Info IGN021).
    Approximate = 1,
    // 굽기가 평가하지 못한다(Error IGN005).
    Unsupported = 2,
    // 번역 모듈에 남으면 안 되는 값이다(Error IGN033 detail 3 — 평가기 계약 위반).
    Contract = 3
};

} // namespace rocks::bake_material
