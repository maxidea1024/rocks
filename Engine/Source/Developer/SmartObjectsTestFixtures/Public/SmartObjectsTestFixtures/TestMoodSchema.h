#pragma once

#include <Meta/Annotations.h>
#include <SmartObjects/SmartObjectConditionSchema.h>
#include <WorldConditions/WorldConditionDataDesc.h>

namespace rocks::smart_object_fixture {

// 기본 문맥에 Mood를 더한 스키마다.
ROCKS_CLASS()
class TestMoodSchema final : public SmartObjectConditionSchema {
    ROCKS_GENERATED_BODY()

public:
    static constexpr StringView MoodName = "Mood";

    explicit TestMoodSchema(Allocator& allocator) noexcept : SmartObjectConditionSchema(allocator) {
    }

    Span<const WorldConditionDataDesc> ContextDataDescs() const noexcept override;
};

} // namespace rocks::smart_object_fixture
