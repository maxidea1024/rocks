#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks {

class EffectDataReader;
class EffectRuntimeRule;

// 효과에 붙이는 규칙 하나의 저장 값이다(UE UGameplayEffectComponent — Docs/Design/Abilities 5.1절).
// AbilityEffect::rules에 넣는 하위 객체다. 엔진이 주는 규칙은 값만 있다. 게임이 만든 규칙은
// CreateRuntimeRule로 실행 객체를 만든다. 한 효과에 같은 종류는 하나만 둔다.
//
// 사용 예(대상이 쓰러져 있으면 듣지 않는 효과):
//   ROCKS_CLASS()
//   class NeedsStandingRule final : public EffectRule {
//       ROCKS_GENERATED_BODY()
//   public:
//       explicit NeedsStandingRule(Allocator& allocator) noexcept : EffectRule(allocator) {}
//       Result<UniquePtr<EffectRuntimeRule>>
//       CreateRuntimeRule(EffectDataReader& reader) const noexcept override {
//           return reader.MakeRule<NeedsStandingRuntime>(maxTilt);
//       }
//       ROCKS_PROPERTY(Edit, Category = "Rule") float maxTilt = 30.0f;
//   };
ROCKS_CLASS(Abstract)
class ROCKS_ABILITIES_API EffectRule : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectRule(Allocator& allocator) noexcept;
    ~EffectRule() noexcept;

    // 실행 객체를 만든다. 효과의 사본을 만들 때와 쿠킹 검사에서 부른다. 틀린 데이터는 reader가
    // 모으므로 오류로 돌려주지 않는다. 이 함수를 고쳐 쓰지 않은 규칙과 빈 포인터는 데이터의
    // 잘못이다. 오류: 할당 실패처럼 만들기를 그만두어야 하는 것.
    virtual Result<UniquePtr<EffectRuntimeRule>>
    CreateRuntimeRule(EffectDataReader& reader) const noexcept;
};

} // namespace rocks
