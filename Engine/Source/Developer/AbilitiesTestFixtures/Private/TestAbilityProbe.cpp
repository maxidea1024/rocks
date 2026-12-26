#include <AbilitiesTestFixtures/TestAbilityProbe.h>
#include <Core/Assert.h>

namespace rocks::abilities_fixture {

namespace {

TestAbilityProbe* currentAbilityProbe = nullptr;

} // namespace

TestAbilityProbe::TestAbilityProbe() noexcept {
    ROCKS_ASSERT(currentAbilityProbe == nullptr);
    currentAbilityProbe = this;
}

TestAbilityProbe::~TestAbilityProbe() {
    currentAbilityProbe = nullptr;
}

TestAbilityProbe* TestAbilityProbe::Current() noexcept {
    return currentAbilityProbe;
}

} // namespace rocks::abilities_fixture
