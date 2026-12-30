#include <AbilitiesTestFixtures/TestCueProbe.h>
#include <Core/Assert.h>

namespace rocks::abilities_fixture {

namespace {

TestCueProbe* currentCueProbe = nullptr;

} // namespace

TestCueProbe::TestCueProbe() noexcept {
    ROCKS_ASSERT(currentCueProbe == nullptr);
    currentCueProbe = this;
}

TestCueProbe::~TestCueProbe() {
    currentCueProbe = nullptr;
}

TestCueProbe* TestCueProbe::Current() noexcept {
    return currentCueProbe;
}

} // namespace rocks::abilities_fixture
