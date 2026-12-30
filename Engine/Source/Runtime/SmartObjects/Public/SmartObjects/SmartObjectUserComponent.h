#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <SmartObjects/SmartObjectSlotValidationFilter.h>
#include <World/Component.h>

namespace rocks {

// Smart Object를 쓰는 Actor의 값이다(UE USmartObjectUserComponent — Docs/Design/SmartObject 5.2절).
// 입구를 찾는 요청이 filter를 주지 않으면 사용자 Actor의 이 컴포넌트에서 고른다. 없어도 된다.
//
// 사용 예(큰 캐릭터):
//   auto added = world.AddComponent<SmartObjectUserComponent>(ogre);
//   (void)world.With<SmartObjectUserComponent>(added.Value(), [](auto& user) noexcept {
//       user.validationFilter = ClassRef<SmartObjectSlotValidationFilter>::Of<LargeUserFilter>();
//   });
ROCKS_CLASS(DisplayName = "Smart Object User", Category = "AI")
class ROCKS_SMARTOBJECTS_API SmartObjectUserComponent : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit SmartObjectUserComponent(Allocator& allocator) noexcept : Component(allocator) {
    }

    // 비면 SmartObjectSlotValidationFilter다.
    ROCKS_PROPERTY(Edit, Category = "SmartObject")
    ClassRef<SmartObjectSlotValidationFilter> validationFilter;
};

} // namespace rocks
