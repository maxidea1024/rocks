#pragma once

#include <Meta/Annotations.h>
#include <WorldConditions/WorldConditionSchema.h>

namespace rocks::world_condition_fixture {

// 시험이 문맥 data 서술을 정하는 스키마다. TestRefusedCondition만 받지 않는다.
ROCKS_CLASS()
class TestConditionSchema final : public WorldConditionSchema {
    ROCKS_GENERATED_BODY()

public:
    explicit TestConditionSchema(Allocator& allocator) noexcept : WorldConditionSchema(allocator) {
    }

    Span<const WorldConditionDataDesc> ContextDataDescs() const noexcept override {
        return descs;
    }

    bool IsConditionAllowed(const TypeLease& type) const noexcept override;

    // 시험이 가진 배열이다.
    ROCKS_NATIVE() Span<const WorldConditionDataDesc> descs;
};

} // namespace rocks::world_condition_fixture
