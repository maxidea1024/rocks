#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <PropertyBinding/PropertyBindingSegment.h>

namespace rocks {

// 정의의 매개변수 하나를 정의 안의 값에 넣는 규칙이다(UE FSmartObjectDefinitionPropertyBinding —
// Docs/Design/SmartObject 7.3절).
//
// 사용 예(매개변수 Marker를 자리의 행동 값에 넣는다):
//   auto index = registry.AddElement(access, definition, data.parameterBindings);
//   SmartObjectParameterBinding& binding = *data.parameterBindings[index.Value()];
//   PropertyBindingSegment from;
//   from.field = markerId;        // 정의의 parameters에 있는 서술 id
//   (void)binding.source.TryPushBack(from);
//   PropertyBindingSegment to;
//   to.field = markerFieldId;     // 행동 클래스의 필드 id
//   (void)binding.path.TryPushBack(to);
//   (void)registry.SetElementReference(access, definition, data.parameterBindings, index.Value(),
//                                      binding.target, behavior);
ROCKS_STRUCT()
struct ROCKS_SMARTOBJECTS_API SmartObjectParameterBinding {
    ROCKS_GENERATED_BODY()

    explicit SmartObjectParameterBinding(Allocator& allocator) noexcept
        : source(allocator), path(allocator) {
    }

    // 매개변수 묶음 안의 경로다. 첫 단계는 매개변수의 id다.
    ROCKS_PROPERTY(Edit, Category = "Binding") Array<PropertyBindingSegment> source;
    // 값을 받을 객체다. 정의 자신이거나 그 하위 객체(자리, 조건, 행동)다.
    ROCKS_PROPERTY(Edit, Category = "Binding") ObjectRef<Object> target;
    // target 안의 경로다.
    ROCKS_PROPERTY(Edit, Category = "Binding") Array<PropertyBindingSegment> path;
};

} // namespace rocks
