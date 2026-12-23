#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Object/PropertyBag.h>

namespace rocks {

class StateTree;

// 다른 StateTree 에셋과, 그 전역 매개변수 가운데 바꿀 값이다(UE FStateTreeReference —
// Docs/Design/StateTree 11.17절). 노드나 컴포넌트가 필드로 저장한다.
//
// 사용 예(전역 매개변수 Range만 바꾼다. rangeId는 에셋의 그 서술 id다):
//   reference.parameters = /* aimTree의 전역 매개변수 사본 */;
//   static_cast<void>(reference.parameters.SetFloat64(rangeName, 500.0));
//   static_cast<void>(reference.parameterOverrides.TryPushBack(rangeId));
ROCKS_STRUCT()
struct ROCKS_STATETREE_API StateTreeReference {
    ROCKS_GENERATED_BODY()

    explicit StateTreeReference(Allocator& allocator) noexcept : parameterOverrides(allocator) {
    }

    // 부를 에셋이다(UE StateTree). 스키마가 부르는 쪽과 같아야 한다.
    ROCKS_PROPERTY(Edit, Category = "StateTree") ObjectRef<StateTree> asset;
    // 바꿀 값이 든 묶음이다(UE Parameters). 서술 id로 에셋의 전역 매개변수와 맞춘다.
    ROCKS_PROPERTY(Edit, Category = "StateTree") PropertyBag parameters;
    // parameters에서 쓸 서술의 id다(UE PropertyOverrides). 여기 없는 것은 에셋의 기본값이고, 에셋의
    // 기본값이 바뀌면 따라간다.
    ROCKS_PROPERTY(Edit, Category = "StateTree") Array<Guid> parameterOverrides;
};

} // namespace rocks
