#include <AbilitiesTestFixtures/TestTargetReticle.generated.h>
#include <AbilitiesTestFixtures/TestTargetReticle.h>
#include <Base/InitializerList.h>
#include <World/Actor.generated.h>
#include <World/Primitives/BoxComponent.generated.h>

namespace rocks::abilities_fixture {

namespace {

constexpr Vec3d ReticleHalf(30.0, 30.0, 30.0);

} // namespace

TestTargetReticle::TestTargetReticle(Allocator& allocator) noexcept : TargetReticle(allocator) {
}

TestTargetReticle::~TestTargetReticle() noexcept {
}

Result<void> TestTargetReticle::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    return context.With(&TestTargetReticle::box, [](BoxComponent& shape) noexcept {
        if (auto sized = shape.SetBoxExtent(ReticleHalf); !sized) {
            return sized;
        }

        return shape.SetCollisionProfileName("BlockAllDynamic");
    });
}

Result<void> TestTargetReticle::OnAwake() noexcept {
    awakenedAt = ActorLocation();
    return TargetReticle::OnAwake();
}

void TestTargetReticle::OnAimChanged() noexcept {
    ++changes;
    if (hook) {
        hook();
    }
}

} // namespace rocks::abilities_fixture
