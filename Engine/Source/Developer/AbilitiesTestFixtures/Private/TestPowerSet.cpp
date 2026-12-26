#include <AbilitiesTestFixtures/TestPowerSet.h>

namespace rocks::abilities_fixture {

TestPowerSet::~TestPowerSet() noexcept = default;

AttributeStackRule TestPowerSet::StackRule(const AttributeKey& attribute) const noexcept {
    return Is(attribute, moveSpeed) ? AttributeStackRule::MostNegativeAndAllPositive
                                    : AttributeStackRule::All;
}

} // namespace rocks::abilities_fixture
