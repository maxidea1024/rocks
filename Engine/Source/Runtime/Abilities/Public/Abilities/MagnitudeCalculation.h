#pragma once

#include <Abilities/MagnitudeRuntimeCalculation.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks {

class EffectDataReader;

// 게임이 짠 크기 계산의 저장 값이다(UE UGameplayModMagnitudeCalculation — Docs/Design/Abilities
// 5.5절). CalculatedMagnitude에 넣는 하위 객체다.
//
// 사용 예(잃은 체력만큼 세지는 크기):
//   ROCKS_CLASS()
//   class MissingHealthCalculation final : public MagnitudeCalculation {
//       ROCKS_GENERATED_BODY()
//   public:
//       explicit MissingHealthCalculation(Allocator& allocator) noexcept
//           : MagnitudeCalculation(allocator) {}
//       Result<UniquePtr<MagnitudeRuntimeCalculation>>
//       CreateRuntimeCalculation(EffectDataReader& reader) const noexcept override {
//           EffectCaptureIndex health;
//           if (auto read = reader.Capture(AttributeKey::Of<HealthSet>("health"),
//                                          AttributeCaptureSide::Source, false, health); !read) {
//               return Result<UniquePtr<MagnitudeRuntimeCalculation>>::Failure(read.Error());
//           }
//           return reader.MakeCalculation<MissingHealthRuntime>(health, fullHealth);
//       }
//       ROCKS_PROPERTY(Edit, Category = "Calculation") float fullHealth = 100.0f;
//   };
ROCKS_CLASS(Abstract)
class ROCKS_ABILITIES_API MagnitudeCalculation : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit MagnitudeCalculation(Allocator& allocator) noexcept;
    ~MagnitudeCalculation() noexcept;

    // 실행 객체를 만든다. 읽을 수치는 여기서 reader.Capture로 말한다. 나머지는
    // EffectRule::CreateRuntimeRule과 같다.
    virtual Result<UniquePtr<MagnitudeRuntimeCalculation>>
    CreateRuntimeCalculation(EffectDataReader& reader) const noexcept = 0;
};

} // namespace rocks
