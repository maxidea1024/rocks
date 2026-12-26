#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <SmartObjects/SmartObjectLocationType.h>
#include <SmartObjects/SmartObjectSlotValidationParams.h>

namespace rocks {

// 자리에 갈 수 있는지 확인하는 값의 묶음이다(UE USmartObjectSlotValidationFilter —
// Docs/Design/SmartObject 5.2절). 객체를 만들지 않고 클래스로 고른다. 값은 클래스의 생성자가 정한
// 것이다. 게임은 파생해 생성자에서 바꾼다.
//
// 사용 예:
//   ROCKS_CLASS()
//   class LargeUserFilter final : public SmartObjectSlotValidationFilter {
//       ROCKS_GENERATED_BODY()
//   public:
//       explicit LargeUserFilter(Allocator& allocator) noexcept
//           : SmartObjectSlotValidationFilter(allocator) {
//           entry.userCapsule.radius = 80.0f;
//       }
//   };
ROCKS_CLASS()
class ROCKS_SMARTOBJECTS_API SmartObjectSlotValidationFilter : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit SmartObjectSlotValidationFilter(Allocator& allocator) noexcept
        : entry(allocator), exit(allocator) {
    }

    const SmartObjectSlotValidationParams&
    ParamsFor(SmartObjectLocationType locationType) const noexcept {
        return locationType == SmartObjectLocationType::Exit && !useEntryParamsForExit ? exit
                                                                                       : entry;
    }

    // 들어갈 때의 값이다.
    ROCKS_PROPERTY(Edit, Category = "SlotValidation") SmartObjectSlotValidationParams entry;
    // 나올 때도 entry를 쓴다.
    ROCKS_PROPERTY(Edit, Category = "SlotValidation") bool useEntryParamsForExit = true;
    ROCKS_PROPERTY(Edit, Category = "SlotValidation", EnableIf = "!useEntryParamsForExit")
    SmartObjectSlotValidationParams exit;
};

} // namespace rocks
