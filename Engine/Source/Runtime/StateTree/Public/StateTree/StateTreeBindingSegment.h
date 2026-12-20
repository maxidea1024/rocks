#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// binding 경로 세그먼트의 "원소 아님" 값이다(StateTreeBindingSegment::arrayIndex).
inline constexpr int32 StateTreeBindingNoIndex = -1;

// property binding 경로의 한 단계다(UE FPropertyBindingPathSegment — Docs/Design/StateTree 7.4절).
// 필드는 이름이 아니라 리플렉션 안정 필드 id로 가리킨다(이름을 바꿔도 같다 — SRD50).
//
// 사용 예(instance struct 멤버 amount):
//   StateTreeBindingSegment segment;
//   segment.field = FieldIdOf("amount");   // 시험·편집기가 스키마에서 얻은 필드 id
ROCKS_STRUCT()
struct ROCKS_STATETREE_API StateTreeBindingSegment {
    ROCKS_GENERATED_BODY()

    // 필드 id다(리플렉션 안정 id).
    ROCKS_PROPERTY(Edit, Category = "Binding") Guid field;
    // 배열 원소 번호다(StateTreeBindingNoIndex = 원소 아님, 그 밖의 음수는 컴파일 Error).
    ROCKS_PROPERTY(Edit, Category = "Binding") int32 arrayIndex = StateTreeBindingNoIndex;
    // InstancedStruct 단계에서 담긴 struct 형식 id다(그 밖은 빈 값). 노드 소스·대상은 컴파일이
    // instance 기본값에서 다시 채우고, 문맥 data 소스만 이 값을 쓴다(7.6절 0).
    ROCKS_PROPERTY(Edit, Category = "Binding") Guid instancedType;
};

} // namespace rocks
