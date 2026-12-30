#pragma once

#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <WorldConditions/WorldConditionSchema.h>

namespace rocks {

// 객체와 자리의 선택 조건이 쓰는 스키마다(UE USmartObjectWorldConditionSchema —
// Docs/Design/SmartObject 4.10절). 모든 WorldCondition 파생을 받는다. 게임은 파생해 문맥 data를
// 더한다: 기반의 것을 먼저 넣고 뒤에 붙인다.
//
// 문맥 data: UserActor(Dynamic), SmartObjectActor·SmartObjectHandle·SlotHandle(Persistent).
ROCKS_CLASS()
class ROCKS_SMARTOBJECTS_API SmartObjectConditionSchema : public WorldConditionSchema {
    ROCKS_GENERATED_BODY()

public:
    // 자리를 찾는 Actor다. 사용자 값이 Actor를 주지 않으면 비어 있다.
    static constexpr StringView UserActorName = "UserActor";
    // 객체의 컴포넌트를 가진 Actor다. 컴포넌트가 묶이지 않았으면 비어 있다.
    static constexpr StringView SmartObjectActorName = "SmartObjectActor";
    static constexpr StringView SmartObjectHandleName = "SmartObjectHandle";
    // 객체 전체의 조건을 평가할 때는 비어 있다.
    static constexpr StringView SlotHandleName = "SlotHandle";

    explicit SmartObjectConditionSchema(Allocator& allocator) noexcept
        : WorldConditionSchema(allocator) {
    }

    Span<const WorldConditionDataDesc> ContextDataDescs() const noexcept override;

    bool IsConditionAllowed(const TypeLease& type) const noexcept override;
};

} // namespace rocks
