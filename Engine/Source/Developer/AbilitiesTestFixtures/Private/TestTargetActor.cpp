#include <Abilities/AbilityTargetData.h>
#include <AbilitiesTestFixtures/TestTargetActor.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Span.h>

namespace rocks::abilities_fixture {

TestTargetActor::TestTargetActor(Allocator& allocator) noexcept : AbilityTargetActor(allocator) {
}

TestTargetActor::~TestTargetActor() noexcept {
}

void TestTargetActor::Tell(TestTargetCall call) noexcept {
    ++calls[static_cast<usize>(call)];
    if (hook) {
        hook(call);
    }
}

Result<void> TestTargetActor::OnAwake() noexcept {
    Tell(TestTargetCall::Awake);
    return AbilityTargetActor::OnAwake();
}

void TestTargetActor::OnEnable() noexcept {
    AbilityTargetActor::OnEnable();
    Tell(TestTargetCall::Enable);
}

void TestTargetActor::OnStartTargeting() noexcept {
    Tell(TestTargetCall::Start);
}

void TestTargetActor::OnStopTargeting() noexcept {
    Tell(TestTargetCall::Stop);
}

void TestTargetActor::OnAim() noexcept {
    Tell(TestTargetCall::Aim);
}

bool TestTargetActor::CanConfirm() const noexcept {
    return confirms;
}

bool TestTargetActor::AcceptsTarget(ObjectHandle actor) const noexcept {
    return actor != refused;
}

Result<void> TestTargetActor::CollectTargets(AbilityTargetData& targets) noexcept {
    Tell(TestTargetCall::Collect);
    if (failure != ErrorCode::None) {
        return Result<void>::Failure(failure);
    }

    return target.IsNull() || !Passes(target)
               ? Result<void>::Success()
               : targets.AddActors(Span<const ObjectHandle>(&target, 1));
}

} // namespace rocks::abilities_fixture
