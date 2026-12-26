#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/TypeLease.h>
#include <WorldConditions/WorldConditionDataDesc.h>

namespace rocks {

// 조건 식의 스키마다(UE UWorldConditionSchema — Docs/Design/SmartObject 2.2절). 식을 쓰는 쪽마다
// 파생해 문맥 data와 받는 조건 클래스를 정한다. 에셋 하위 객체로 둔다. 만들기가 읽고 실행 사본은
// 쥐지 않는다.
//
// 사용 예:
//   ROCKS_CLASS()
//   class DoorConditionSchema final : public WorldConditionSchema {
//       ROCKS_GENERATED_BODY()
//   public:
//       Span<const WorldConditionDataDesc> ContextDataDescs() const noexcept override;
//       bool IsConditionAllowed(const TypeLease& type) const noexcept override {
//           return type.IsA(TypeIdOf<DoorCondition>());
//       }
//   };
ROCKS_CLASS(Abstract)
class ROCKS_WORLDCONDITIONS_API WorldConditionSchema : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit WorldConditionSchema(Allocator& allocator) noexcept {
        (void)allocator;
    }

    // 평가하는 쪽이 채울 문맥 data다. 배열과 이름은 이 객체가 사는 동안 유효해야 한다.
    virtual Span<const WorldConditionDataDesc> ContextDataDescs() const noexcept {
        return {};
    }

    // 조건 클래스를 받는지다(UE IsStructAllowed). 거짓이면 그 조건이 든 식은 만들기 Error다.
    virtual bool IsConditionAllowed(const TypeLease& type) const noexcept {
        (void)type;
        return false;
    }
};

} // namespace rocks
