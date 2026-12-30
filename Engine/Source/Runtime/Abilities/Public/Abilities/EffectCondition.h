#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks {

class EffectDataReader;
class EffectRuntimeCondition;

// 효과를 적용할지 정하는 직접 짠 조건의 저장 값이다(UE UGameplayEffectCustomApplicationRequirement
// — Docs/Design/Abilities 5.2절). EffectCustomCondition에 넣는 하위 객체다.
//
// 사용 예:
//   ROCKS_CLASS()
//   class IsNightCondition final : public EffectCondition {
//       ROCKS_GENERATED_BODY()
//   public:
//       explicit IsNightCondition(Allocator& allocator) noexcept : EffectCondition(allocator) {}
//       Result<UniquePtr<EffectRuntimeCondition>>
//       CreateRuntimeCondition(EffectDataReader& reader) const noexcept override {
//           return reader.MakeCondition<IsNightRuntime>(startHour);
//       }
//       ROCKS_PROPERTY(Edit, Category = "Condition") float startHour = 20.0f;
//   };
ROCKS_CLASS(Abstract)
class ROCKS_ABILITIES_API EffectCondition : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectCondition(Allocator& allocator) noexcept;
    ~EffectCondition() noexcept;

    // 실행 객체를 만든다. 규칙은 EffectRule::CreateRuntimeRule과 같다.
    virtual Result<UniquePtr<EffectRuntimeCondition>>
    CreateRuntimeCondition(EffectDataReader& reader) const noexcept = 0;
};

} // namespace rocks
