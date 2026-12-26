#include <AbilitiesTestFixtures/TestCueActor.h>
#include <AbilitiesTestFixtures/TestCueProbe.h>

namespace rocks::abilities_fixture {

TestCueActor::TestCueActor(Allocator& allocator) noexcept : AbilityCueActor(allocator) {
}

TestCueActor::~TestCueActor() noexcept {
}

void TestCueActor::Tell(TestCueActorCall call, ObjectHandle target,
                        const AbilityCueParameters& parameters) noexcept {
    TestCueProbe* const probe = TestCueProbe::Current();
    if (probe != nullptr && probe->onActor) {
        probe->onActor(*this, call, target, parameters);
    }
}

Result<void> TestCueActor::OnAwake() noexcept {
    Tell(TestCueActorCall::Awake);
    const TestCueProbe* const probe = TestCueProbe::Current();
    return probe != nullptr && probe->actorsFail ? Result<void>::Failure(ErrorCode::InvalidArgument)
                                                 : Result<void>::Success();
}

void TestCueActor::OnEnable() noexcept {
    Tell(TestCueActorCall::Enable);
}

void TestCueActor::OnDisable() noexcept {
    Tell(TestCueActorCall::Disable);
}

void TestCueActor::OnDestroy(EndPlayReason reason) noexcept {
    Tell(TestCueActorCall::Destroy);
    AbilityCueActor::OnDestroy(reason);
}

void TestCueActor::OnCueStarted(ObjectHandle target,
                                const AbilityCueParameters& parameters) noexcept {
    Tell(TestCueActorCall::Started, target, parameters);
}

void TestCueActor::OnCueActive(ObjectHandle target,
                               const AbilityCueParameters& parameters) noexcept {
    Tell(TestCueActorCall::Active, target, parameters);
}

void TestCueActor::OnCueExecuted(ObjectHandle target,
                                 const AbilityCueParameters& parameters) noexcept {
    Tell(TestCueActorCall::Executed, target, parameters);
}

void TestCueActor::OnCueRemoved(ObjectHandle target,
                                const AbilityCueParameters& parameters) noexcept {
    Tell(TestCueActorCall::Removed, target, parameters);
}

bool TestCueActor::OnRecycle() noexcept {
    Tell(TestCueActorCall::Recycle);
    const TestCueProbe* const probe = TestCueProbe::Current();
    return probe == nullptr || probe->actorsRecycle;
}

} // namespace rocks::abilities_fixture
