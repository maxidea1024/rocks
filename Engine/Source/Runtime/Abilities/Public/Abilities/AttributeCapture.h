#pragma once

#include <Abilities/AttributeCaptureSide.h>
#include <Abilities/AttributeKey.h>

namespace rocks {

// 효과가 크기를 셈하려고 읽는 수치다(UE FGameplayEffectAttributeCaptureDefinition —
// Docs/Design/Abilities 3.3절). 효과의 사본이 모아 두고, 적용할 때 한 번씩만 잡는다.
struct AttributeCapture {
    AttributeKey attribute{};
    AttributeCaptureSide side = AttributeCaptureSide::Source;
    // 참이면 적용 값을 만들 때의 수로 굳는다.
    bool snapshot = false;

    friend constexpr bool operator==(const AttributeCapture&,
                                     const AttributeCapture&) noexcept = default;
};

} // namespace rocks
