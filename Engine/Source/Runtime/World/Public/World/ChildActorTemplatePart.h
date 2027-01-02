#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Meta/Annotations.h>
#include <Object/PropertyBag.h>

namespace rocks {

// 자식 Actor 템플릿의 한 부분이다(Docs/Design/EngineRuntime 47.12절). 자식 Actor나 그 선언
// subobject 하나에 줄 값 가운데 클래스 기본값과 다른 것만 담는다. 묶음 하나가 최상위 필드 하나이고,
// 묶음 속성의 id가 그 필드의 ID다. 직접 채우지 않고 World::CaptureChildActorTemplate으로 만든다.
ROCKS_STRUCT()
struct ChildActorTemplatePart {
    ROCKS_GENERATED_BODY()

    explicit ChildActorTemplatePart(Allocator& allocator) noexcept
        : values(allocator), lazyValues(allocator) {
    }

    // 선언 subobject의 SubobjectGuid다. 0이면 Actor 자신이다.
    ROCKS_PROPERTY() Guid subobject;
    ROCKS_PROPERTY() Array<PropertyBag> values;
    // 대상 필드가 LazyLoad인 값이다. 에셋을 레벨과 함께 읽지 않도록 따로 둔다.
    ROCKS_PROPERTY(LazyLoad) Array<PropertyBag> lazyValues;
};

} // namespace rocks
