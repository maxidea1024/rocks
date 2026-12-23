#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>

namespace rocks {

// 정의의 잘못 하나다(UE USmartObjectDefinition::Validate의 오류 — Docs/Design/SmartObject 3.6절).
// 편집기는 이 값으로 해당 칸을 표시한다.
struct SmartObjectDefinitionIssue {
    enum class Kind : uint8 {
        // 자리가 없다.
        NoSlots,
        // 자리 수가 SmartObjectMaxSlots를 넘는다.
        TooManySlots,
        // slots[slot]이 비어 있다.
        EmptySlot,
        // slots[slot]의 객체를 읽지 못한다. 예: 파괴됐다.
        UnreadableSlot,
        // slots[slot]의 객체가 앞에서도 나온다.
        RepeatedSlot,
        // slots[slot]의 id가 비었거나 앞 자리와 같다.
        InvalidSlotId,
        // 자리의 위치나 방향이 유한하지 않다.
        InvalidSlotTransform,
        // 행동 목록의 item번째가 비어 있다(slot이 NoSlot이면 defaultBehaviors).
        EmptyBehavior,
        // 자리에도 정의에도 행동이 없다.
        MissingBehavior,
        // 사용자 태그 질의의 모양이 깨졌다(slot이 NoSlot이면 객체의 질의).
        MalformedUserTagFilter,
        // 조건이 있는데 conditionSchema가 비어 있다(slot이 NoSlot이면 preconditions).
        MissingConditionSchema,
        // definitionData의 item번째 SmartObjectSlotEntrance에 유한하지 않은 값이 있거나, 길을
        // 확인하는데 transitionCheckRadius가 0 이하다.
        InvalidEntrance,
        // definitionData의 item번째 SmartObjectSlotUserCollision이 쓸 수 없는 크기의 capsule을
        // 쓴다.
        InvalidUserCollision,
        // definitionData의 item번째 SmartObjectSlotLink의 linkedSlotId가 비었거나 정의에 없다.
        UnknownLinkedSlot
    };

    static constexpr uint32 NoSlot = NumericLimits<uint32>::Max();

    friend constexpr bool operator==(const SmartObjectDefinitionIssue&,
                                     const SmartObjectDefinitionIssue&) noexcept = default;

    Kind kind = Kind::NoSlots;
    uint32 slot = NoSlot;
    uint32 item = 0;
};

// kind의 영어 설명이다(정적 문자열). 예: "the slot has no behavior and the definition has no
// default one".
ROCKS_SMARTOBJECTS_API const char*
DescribeSmartObjectIssue(SmartObjectDefinitionIssue::Kind kind) noexcept;

} // namespace rocks
