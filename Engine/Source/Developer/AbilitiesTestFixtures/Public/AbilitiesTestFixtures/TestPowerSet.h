#pragma once

#include <Abilities/AttributeSet.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks::abilities_fixture {

// 힘과 거기서 이어지는 수치의 묶음이다. moveSpeed는 가장 센 감소 하나만 듣는다.
ROCKS_CLASS()
class ROCKS_ABILITIESTESTFIXTURES_API TestPowerSet final : public AttributeSet {
    ROCKS_GENERATED_BODY()

public:
    explicit TestPowerSet(Allocator& allocator) noexcept : AttributeSet(allocator) {
    }

    ~TestPowerSet() noexcept;

    AttributeStackRule StackRule(const AttributeKey& attribute) const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Power") AttributeValue strength { 10.0f, 10.0f };
    ROCKS_PROPERTY(Edit, Category = "Power") AttributeValue attack { 0.0f, 0.0f };
    ROCKS_PROPERTY(Edit, Category = "Power") AttributeValue damage { 0.0f, 0.0f };
    ROCKS_PROPERTY(Edit, Category = "Power") AttributeValue moveSpeed { 600.0f, 600.0f };
};

} // namespace rocks::abilities_fixture
