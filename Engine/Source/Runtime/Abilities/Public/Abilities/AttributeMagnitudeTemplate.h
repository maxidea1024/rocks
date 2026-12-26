#pragma once

#include <Abilities/AttributeCaptureValue.h>
#include <Abilities/CurveRowTemplate.h>
#include <Abilities/LeveledValueTemplate.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Tags/TagIdSet.h>

namespace rocks {

// AttributeMagnitude의 실행 값이다(Docs/Design/Abilities 3.4절).
struct AttributeMagnitudeTemplate {
    AttributeMagnitudeTemplate(const tags::TagDictionary& dictionary, Allocator& allocator) noexcept
        : sourceTags(dictionary, allocator), targetTags(dictionary, allocator) {
    }

    // AbilityEffectTemplate::captures 안의 번호다.
    uint32 capture = 0;
    AttributeCaptureValue value = AttributeCaptureValue::Current;
    uint8 channel = 0;
    // 비면 읽은 수치를 그대로 쓴다.
    SharedPtr<const CurveRowTemplate> curve;
    tags::TagIdSet sourceTags;
    tags::TagIdSet targetTags;
    LeveledValueTemplate coefficient{};
    LeveledValueTemplate preAdd{};
    LeveledValueTemplate postAdd{};
};

} // namespace rocks
