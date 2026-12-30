#pragma once

#include <Ai/DataProviders/AiDataProvider.h>
#include <Ai/DataProviders/AiDataProviderBindContext.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/InstancedStruct.h>

namespace rocks {

// 기본값과 선택 provider binding을 가진 float 값이다(UE FAIDataProviderFloatValue —
// Docs/Design/AiRuntime 11.3절). binding이 비면 defaultValue가 값이다(UE IsDynamic 거짓).
//
// 사용 예:
//   AiDataProviderFloatValue radius;
//   radius.defaultValue = 500.0f;
//   const float value = radius.Value(AiDataProviderBindContext{&world, owner, queryId});
ROCKS_STRUCT()
struct ROCKS_AI_API AiDataProviderFloatValue {
    ROCKS_GENERATED_BODY()

    AiDataProviderFloatValue() noexcept = default;

    explicit AiDataProviderFloatValue(float value) noexcept : defaultValue(value) {
    }

    // provider가 있는지다(UE IsDynamic).
    bool IsDynamic() const noexcept {
        return !binding.IsEmpty();
    }

    // 값이다: binding이 있으면 provider의 float 값, 비었거나 묶지 못하면(원인 Error 로그)
    // defaultValue다.
    float Value(const AiDataProviderBindContext& context) const noexcept;

    // other를 깊이 복사한다(binding은 allocator로). 실패(할당·복사할 수 없는 struct)면 이것은
    // 그대로다.
    Result<void> TryCopyFrom(const AiDataProviderFloatValue& other, Allocator& allocator) noexcept;

    // provider가 없을 때의 값이다(UE DefaultValue).
    ROCKS_PROPERTY(Edit, Category = "Value", Help = "Value used when no provider is bound.")
    float defaultValue = 0.0f;
    // 값을 주는 provider 설정이다(UE DataBinding — 비면 정적 값).
    ROCKS_PROPERTY(Edit, Category = "Value", Help = "Optional provider that supplies the value.")
    InstancedStruct<AiDataProvider> binding;
};

} // namespace rocks
