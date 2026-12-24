#pragma once

#include <AbilitiesTestFixtures/TestVitalsSet.h>

namespace rocks::abilities_fixture {

// 방어력이 더 있는 체력 묶음이다. TestEliteVitalsSet과 기반이 같아 체력이 겹친다.
ROCKS_CLASS()
class ROCKS_ABILITIESTESTFIXTURES_API TestGuardVitalsSet final : public TestVitalsSet {
    ROCKS_GENERATED_BODY()

public:
    explicit TestGuardVitalsSet(Allocator& allocator) noexcept : TestVitalsSet(allocator) {
    }

    ~TestGuardVitalsSet() noexcept;

    ROCKS_PROPERTY(Edit, Category = "Vitals") AttributeValue armor { 5.0f, 5.0f };
};

} // namespace rocks::abilities_fixture
