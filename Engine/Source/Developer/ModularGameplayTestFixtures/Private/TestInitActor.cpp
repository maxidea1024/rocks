#include <ModularGameplayTestFixtures/TestInitActor.h>

namespace rocks::modular_gameplay_fixture {

Result<void> TestInitActor::OnAwake() noexcept {
    return feature.IsNone() ? Result<void>::Success() : participation.Register(*this);
}

void TestInitActor::OnDestroy(EndPlayReason) noexcept {
    participation.Unregister(*this);
}

} // namespace rocks::modular_gameplay_fixture
