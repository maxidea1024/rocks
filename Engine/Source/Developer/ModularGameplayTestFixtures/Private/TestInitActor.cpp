#include <ModularGameplayTestFixtures/TestInitActor.h>

namespace rocks::modular_gameplay_fixture {

Name SharedInitFeature;

Result<void> TestInitActor::OnAwake() noexcept {
    feature = SharedInitFeature.IsNone() ? feature : SharedInitFeature;
    return feature.IsNone() ? Result<void>::Success() : participation.Register(*this);
}

void TestInitActor::OnDestroy(EndPlayReason) noexcept {
    participation.Unregister(*this);
}

} // namespace rocks::modular_gameplay_fixture
