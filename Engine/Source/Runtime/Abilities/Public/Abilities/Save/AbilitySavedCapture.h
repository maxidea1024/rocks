#pragma once

#include <Abilities/AttributeCaptureSide.h>
#include <Base/Guid.h>
#include <Meta/Annotations.h>

namespace rocks {

// 붙은 효과가 잡아 둔 수치 하나다(Docs/Design/Abilities 10.2절).
ROCKS_STRUCT()
struct AbilitySavedCapture {
    ROCKS_GENERATED_BODY()

    // AttributeKey::field다.
    ROCKS_PROPERTY() Guid attribute;
    ROCKS_PROPERTY() AttributeCaptureSide side = AttributeCaptureSide::Source;
    // 굳힌 수치다.
    ROCKS_PROPERTY() bool snapshot = false;
    ROCKS_PROPERTY() float baseValue = 0.0f;
    // 효과가 읽던 지금 값이다.
    ROCKS_PROPERTY() float currentValue = 0.0f;
};

} // namespace rocks
