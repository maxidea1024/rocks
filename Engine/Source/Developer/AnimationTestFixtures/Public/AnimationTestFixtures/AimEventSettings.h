#pragma once

#include <Animation/ClipEventSettings.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

// 이벤트 설정 시험의 설정이다(Docs/Design/AnimationComposition 8.8절, ACM12c). 문자열이 있어 깊은
// 복사와 할당 실패를 볼 수 있다.
namespace rocks::animation_fixture {

ROCKS_STRUCT()
struct AimEventSettings : ClipEventSettings {
    ROCKS_GENERATED_BODY()

    explicit AimEventSettings(Allocator& allocator) noexcept : note(allocator) {
    }

    ROCKS_PROPERTY(Edit) Name target;
    ROCKS_PROPERTY(Edit) String note;
    ROCKS_PROPERTY(Edit) float strength = 1.0f;
};

} // namespace rocks::animation_fixture
