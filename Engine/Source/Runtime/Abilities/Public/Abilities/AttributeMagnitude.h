#pragma once

#include <Abilities/AttributeCaptureSide.h>
#include <Abilities/AttributeCaptureValue.h>
#include <Abilities/AttributeRef.h>
#include <Abilities/EffectMagnitude.h>
#include <Abilities/LeveledValue.h>
#include <Base/Types.h>
#include <CurveAssets/CurveTableRowRef.h>
#include <Tags/Tag.h>

namespace rocks {

// 수치 하나로 정해지는 크기다(UE FAttributeBasedFloat — Docs/Design/Abilities 3.3절).
//   크기 = 계수 × (읽은 수치 + 앞 더하기) + 뒤 더하기
//
// 사용 예(공격력의 1.5배만큼 체력을 깎는다): attribute = AttackSet.power, side = Source,
// coefficient = −1.5.
ROCKS_CLASS(DisplayName = "Attribute Based")
class ROCKS_ABILITIES_API AttributeMagnitude final : public EffectMagnitude {
    ROCKS_GENERATED_BODY()

public:
    explicit AttributeMagnitude(Allocator& allocator) noexcept
        : EffectMagnitude(allocator), sourceTags(allocator), targetTags(allocator) {
    }

    // 읽을 수치와 그 주인이다.
    ROCKS_PROPERTY(Edit, Category = "Attribute") AttributeRef attribute;
    ROCKS_PROPERTY(Edit, Category = "Attribute")
    AttributeCaptureSide side = AttributeCaptureSide::Source;
    // 켜면 적용 값을 만들 때의 수로 굳는다. 끄면 수치가 바뀔 때 크기도 바뀐다.
    ROCKS_PROPERTY(Edit, Category = "Attribute",
                   Help = "Fix the value when the effect is made instead of following it.")
    bool snapshot = false;
    ROCKS_PROPERTY(Edit, Category = "Attribute", DisplayName = "Read")
    AttributeCaptureValue value = AttributeCaptureValue::Current;
    // value가 UpToChannel일 때 더하는 마지막 단계다.
    ROCKS_PROPERTY(Edit, Category = "Attribute") uint8 channel = 0;
    // 읽은 수치를 이 행에서 찾은 값으로 바꾼다. 비면 그대로 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Attribute") CurveTableRowRef curve;
    // 이 태그를 모두 가진 효과의 변경만 더해 읽는다. 비면 모두 더한다. 바탕값을 읽을 때는 보지
    // 않는다.
    ROCKS_PROPERTY(Edit, Category = "Tags") tags::TagSet sourceTags;
    ROCKS_PROPERTY(Edit, Category = "Tags") tags::TagSet targetTags;

    ROCKS_PROPERTY(Edit, Category = "Formula") LeveledValue coefficient { 1.0f };
    ROCKS_PROPERTY(Edit, Category = "Formula") LeveledValue preAdd;
    ROCKS_PROPERTY(Edit, Category = "Formula") LeveledValue postAdd;
};

} // namespace rocks
