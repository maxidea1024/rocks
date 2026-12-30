#pragma once

#include <Abilities/EffectRuntimeExecution.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks {

class EffectDataReader;

// 여러 수치를 읽고 여러 수치를 바꾸는, 게임이 짠 계산의 저장 값이다(UE
// UGameplayEffectExecutionCalculation — Docs/Design/Abilities 5.6절). EffectExecutionEntry에 넣는
// 하위 객체다. 실행 객체의 예는 EffectRuntimeExecution에 있다.
//
// 사용 예(공격력에서 방어력을 뺀 피해):
//   ROCKS_CLASS()
//   class DamageExecution final : public EffectExecution {
//       ROCKS_GENERATED_BODY()
//   public:
//       explicit DamageExecution(Allocator& allocator) noexcept : EffectExecution(allocator) {}
//       Result<UniquePtr<EffectRuntimeExecution>>
//       CreateRuntimeExecution(EffectDataReader& reader) const noexcept override {
//           EffectCaptureIndex power;
//           if (auto read = reader.Capture(this->power, AttributeCaptureSide::Source, true, power);
//               !read) {
//               return Result<UniquePtr<EffectRuntimeExecution>>::Failure(read.Error());
//           }
//           ...
//           return reader.MakeExecution<DamageRuntime>(power, armor, health);
//       }
//       ROCKS_PROPERTY(Edit, Category = "Execution") AttributeRef power;
//   };
ROCKS_CLASS(Abstract)
class ROCKS_ABILITIES_API EffectExecution : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectExecution(Allocator& allocator) noexcept;
    ~EffectExecution() noexcept;

    // 실행 객체를 만든다. 읽을 수치는 여기서 reader.Capture로 말한다. 나머지는
    // EffectRule::CreateRuntimeRule과 같다.
    virtual Result<UniquePtr<EffectRuntimeExecution>>
    CreateRuntimeExecution(EffectDataReader& reader) const noexcept = 0;
};

} // namespace rocks
