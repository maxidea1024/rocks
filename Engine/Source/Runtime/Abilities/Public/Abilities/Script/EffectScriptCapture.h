#pragma once

#include <Abilities/AttributeCaptureSide.h>
#include <Abilities/AttributeRef.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks {

// Sparks 계산이 이름으로 읽을 수치 하나다(Docs/Design/Abilities 9.7절). UE의
// FGameplayEffectAttributeCaptureDefinition에 이름을 더한 것이다.
//
// 사용 예:
//   EffectScriptCapture armor(allocator);
//   if (auto named = armor.name.TryAssign("Armor"); !named) { return named; }
//   armor.attribute = armorAttribute;
//   armor.side = AttributeCaptureSide::Target;
//   // 스크립트는 Read("Armor")로 읽는다.
ROCKS_STRUCT()
struct EffectScriptCapture {
    ROCKS_GENERATED_BODY()

    explicit EffectScriptCapture(Allocator& allocator) noexcept : name(allocator) {
    }

    // 스크립트가 부르는 이름이다. 한 계산 안에서 겹치지 않는다. ASCII 대소문자를 가리지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Capture") String name;
    ROCKS_PROPERTY(Edit, Category = "Capture") AttributeRef attribute;
    ROCKS_PROPERTY(Edit, Category = "Capture")
    AttributeCaptureSide side = AttributeCaptureSide::Source;
    // 켜면 적용 값을 만들 때의 수로 굳는다.
    ROCKS_PROPERTY(Edit, Category = "Capture") bool snapshot = false;
};

} // namespace rocks
