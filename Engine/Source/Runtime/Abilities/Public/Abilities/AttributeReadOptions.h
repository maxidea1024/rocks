#pragma once

#include <Abilities/AttributeCaptureValue.h>
#include <Base/Types.h>
#include <Core/Optional.h>
#include <Tags/TagIdSet.h>

namespace rocks {

// 잡은 수치를 읽는 방법이다(UE FAggregatorEvaluateParameters — Docs/Design/Abilities 5.5절).
//
// 사용 예(방어력에서 갑옷 태그의 효과가 더한 몫만 읽는다):
//   const Optional<float> plated =
//       context.Read(armor_, {.value = AttributeCaptureValue::Bonus, .sourceFilter = &plate_});
struct AttributeReadOptions {
    AttributeCaptureValue value = AttributeCaptureValue::Current;
    // value가 UpToChannel일 때 더하는 마지막 단계다.
    uint8 channel = 0;
    // 변경을 준 효과의 원본과 대상이 이 태그를 모두 가졌을 때만 더한다. null이거나 비면 모두
    // 더한다. 읽는 동안 살아 있어야 한다.
    const tags::TagIdSet* sourceFilter = nullptr;
    const tags::TagIdSet* targetFilter = nullptr;
    // 수치의 바탕값 대신 여기에서부터 더한다.
    Optional<float> base{};
};

} // namespace rocks
