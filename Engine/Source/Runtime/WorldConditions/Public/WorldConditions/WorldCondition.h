#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <WorldConditions/WorldConditionOperator.h>

namespace rocks {

class WorldConditionBuildContext;
class WorldRuntimeCondition;

// 조건 하나의 저장 값이다(UE FWorldConditionBase의 저장 몫 — Docs/Design/SmartObject 2.1절, SMOD1).
// 에셋 하위 객체이고, 동작은 만들기가 CreateRuntimeCondition으로 만든 WorldRuntimeCondition이
// 가진다.
//
// 사용 예:
//   ROCKS_CLASS()
//   class IsNightCondition final : public WorldCondition {
//       ROCKS_GENERATED_BODY()
//   public:
//       Result<UniquePtr<WorldRuntimeCondition>>
//       CreateRuntimeCondition(WorldConditionBuildContext& context) const noexcept override {
//           return context.MakeCondition<IsNightRuntime>(startHour);
//       }
//       ROCKS_PROPERTY(Edit, Category = "Condition") float startHour = 20.0f;
//   };
ROCKS_CLASS(Abstract)
class ROCKS_WORLDCONDITIONS_API WorldCondition : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit WorldCondition(Allocator& allocator) noexcept {
        (void)allocator;
    }

    // 실행 조건을 만든다. 연산·깊이·뒤집기는 만들기가 채운다. 실패와 빈 포인터는 식 만들기의
    // Error다.
    virtual Result<UniquePtr<WorldRuntimeCondition>>
    CreateRuntimeCondition(WorldConditionBuildContext& context) const noexcept = 0;

    // 앞 조건까지의 답과 묶는 연산이다. 첫 조건은 읽지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Expression")
    WorldConditionOperator conditionOperator = WorldConditionOperator::And;
    // 앞 조건과 이 조건 사이가 몇 겹의 괄호 안인지다(0–4). 첫 조건은 읽지 않는다. 예: A, And 0 B,
    // Or 1 C는 A && (B || C)다. A, And 1 B, Or 0 C는 (A && B) || C다.
    ROCKS_PROPERTY(Edit, Category = "Expression") uint8 expressionDepth = 0;
    // 조건의 답을 뒤집는다.
    ROCKS_PROPERTY(Edit, Category = "Expression") bool invert = false;
};

} // namespace rocks
