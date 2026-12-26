#pragma once

#include <Base/Guid.h>
#include <Meta/Annotations.h>
#include <Tags/Tag.h>

namespace rocks {

// 같은 정의의 다른 자리로 이어지는 이름표다(UE FSmartObjectSlotLinkAnnotation —
// Docs/Design/SmartObject 5.1절). definitionData에 넣는다. 예: 대화 자리 둘이 서로를 "상대"로
// 가리킨다.
ROCKS_STRUCT(DisplayName = "Slot Link")
struct SmartObjectSlotLink {
    ROCKS_GENERATED_BODY()

    // 이어지는 자리의 뜻이다.
    ROCKS_PROPERTY(Edit, Category = "Link") tags::Tag tag;
    // 이어지는 자리의 SmartObjectSlotDefinition::id다. 정의에 없으면 만들기의 Error다.
    ROCKS_PROPERTY(Edit, Category = "Link") Guid linkedSlotId;
};

} // namespace rocks
