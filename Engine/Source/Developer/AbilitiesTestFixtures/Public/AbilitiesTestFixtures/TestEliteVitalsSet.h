#pragma once

#include <AbilitiesTestFixtures/TestVitalsSet.h>

namespace rocks::abilities_fixture {

// 보호막이 더 있는 체력 묶음이다. 체력의 수치는 기반의 것과 같다.
ROCKS_CLASS()
class ROCKS_ABILITIESTESTFIXTURES_API TestEliteVitalsSet final : public TestVitalsSet {
    ROCKS_GENERATED_BODY()

public:
    explicit TestEliteVitalsSet(Allocator& allocator) noexcept : TestVitalsSet(allocator) {
    }

    ~TestEliteVitalsSet() noexcept;

    ROCKS_PROPERTY(Edit, Category = "Vitals") AttributeValue shield { 25.0f, 25.0f };
};

} // namespace rocks::abilities_fixture
