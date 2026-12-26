#include <Platform/Fatal.h>
#include <SmartObjectsTestFixtures/TestSlotFilter.h>

namespace rocks::smart_object_fixture {

namespace {

TestSlotFilter::Configure activeConfigure = nullptr;

} // namespace

TestSlotFilter::Scope::Scope(Configure configure) noexcept {
    if (activeConfigure != nullptr) {
        platform::Fatal("Only one test slot filter setup can be active");
    }

    activeConfigure = configure;
}

TestSlotFilter::Scope::~Scope() {
    activeConfigure = nullptr;
}

TestSlotFilter::TestSlotFilter(Allocator& allocator) noexcept
    : SmartObjectSlotValidationFilter(allocator) {
    if (activeConfigure != nullptr) {
        activeConfigure(*this);
    }
}

} // namespace rocks::smart_object_fixture
