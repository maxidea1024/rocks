#include "RevertTestSupport.h"

#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>

namespace rocks::test::revert {

RevertFixture::RevertFixture(Allocator& allocator) noexcept
    : types(allocator), registration(types, allocator) {
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
}

} // namespace rocks::test::revert
