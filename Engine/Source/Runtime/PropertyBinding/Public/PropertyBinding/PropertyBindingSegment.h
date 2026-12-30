#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// binding 경로 단계의 "원소 아님" 값이다(PropertyBindingSegment::arrayIndex).
inline constexpr int32 PropertyBindingNoIndex = -1;

// 저장하는 property binding 경로의 한 단계다(UE FPropertyBindingPathSegment —
// Docs/Design/StateTree 7.4절). 필드는 이름이 아니라 리플렉션 안정 필드 id로 가리킨다. 이름을
// 바꿔도 같다.
//
// 사용 예(struct 멤버 amount):
//   PropertyBindingSegment segment;
//   segment.field = FieldIdOf("amount");   // 편집기가 스키마에서 얻은 필드 id
ROCKS_STRUCT()
struct ROCKS_PROPERTYBINDING_API PropertyBindingSegment {
    ROCKS_GENERATED_BODY()

    // 필드 id다(리플렉션 안정 id).
    ROCKS_PROPERTY(Edit, Category = "Binding") Guid field;
    // 배열 원소 번호다(PropertyBindingNoIndex = 원소 아님, 그 밖의 음수는 잘못이다).
    ROCKS_PROPERTY(Edit, Category = "Binding") int32 arrayIndex = PropertyBindingNoIndex;
    // InstancedStruct 단계에서 담긴 struct 형식 id다(그 밖은 빈 값). 값을 볼 수 있으면 쓰는 쪽이
    // 값에서 다시 채우고, 볼 수 없는 소스만 이 값을 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Binding") Guid instancedType;
};

} // namespace rocks
