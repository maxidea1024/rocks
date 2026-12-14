#pragma once

#include <Ai/DataProviders/AiDataProviderQueryParams.h>
#include <Meta/Annotations.h>

namespace rocks {

// 범위 안의 난수를 주는 provider다(UE UAIDataProvider_Random — Docs/Design/AiRuntime 11.3절, UE처럼
// QueryParams를 잇는다). 값은 AiSystem 난수 fraction × (max − min) + min이고, int는 반올림, bool은
// int ≠ 0, integer면 float도 int 값이다. 읽을 때마다 새 난수다.
//
// 사용 예:
//   if (auto* random = value.binding.Get<AiDataProviderRandom>()) { random->max = 10.0f; }
ROCKS_STRUCT()
struct ROCKS_AI_API AiDataProviderRandom : public AiDataProviderQueryParams {
    ROCKS_GENERATED_BODY()

    // 아래 끝이다(UE Min, 기본 0).
    ROCKS_PROPERTY(Edit, Category = "AI", Help = "Lower bound of the random number.")
    float min = 0.0f;
    // 위 끝이다(UE Max, 기본 1).
    ROCKS_PROPERTY(Edit, Category = "AI", Help = "Upper bound of the random number.")
    float max = 1.0f;
    // 참이면 float 값도 반올림한 정수다(UE bInteger).
    ROCKS_PROPERTY(Edit, Category = "AI", Help = "The float value is rounded to an integer.")
    bool integer = false;
};

} // namespace rocks
