#include <AbilitiesTestFixtures/TestRuleProbe.h>

namespace rocks::abilities_fixture {

namespace {

TestRuleProbe* cookedRuleProbe = nullptr;

} // namespace

void TestRuleProbe::UseForCooked(TestRuleProbe* probe) noexcept {
    cookedRuleProbe = probe;
}

TestRuleProbe* TestRuleProbe::ForCooked() noexcept {
    return cookedRuleProbe;
}

} // namespace rocks::abilities_fixture
