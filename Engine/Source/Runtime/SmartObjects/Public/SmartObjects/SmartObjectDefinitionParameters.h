#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/PropertyBag.h>

namespace rocks {

// 정의의 매개변수 가운데 한 컴포넌트가 바꿀 값이다(UE FSmartObjectDefinitionReference —
// Docs/Design/SmartObject 7.3절).
//
// 사용 예(매개변수 Marker만 바꾼다. markerId는 정의의 그 서술 id다):
//   SmartObjectDefinitionParameters changes(allocator);
//   changes.values = /* 정의의 parameters 사본 */;
//   (void)changes.values.SetInt64("Marker", 3);
//   (void)changes.overrides.TryPushBack(markerId);
//   (void)component.SetDefinitionParameters(changes);
ROCKS_STRUCT()
struct ROCKS_SMARTOBJECTS_API SmartObjectDefinitionParameters {
    ROCKS_GENERATED_BODY()

    explicit SmartObjectDefinitionParameters(Allocator& allocator) noexcept : overrides(allocator) {
    }

    // other의 값으로 바꾼다. 값은 allocator로 만든다. 실패하면 바꾸지 않는다.
    Result<void> TryAssign(const SmartObjectDefinitionParameters& other,
                           Allocator& allocator) noexcept;

    // 바꿀 값이 든 묶음이다. 서술 id로 정의의 매개변수와 맞춘다.
    ROCKS_PROPERTY(Edit, Category = "Smart Object") PropertyBag values;
    // values에서 쓸 서술의 id다. 여기 없는 매개변수는 정의의 기본값이고, 기본값이 바뀌면 따라간다.
    ROCKS_PROPERTY(Edit, Category = "Smart Object") Array<Guid> overrides;
};

} // namespace rocks
