#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>

// 복제 타입의 hook이다. 시험이 실패와 재진입을 만들고 받은 값의 알림을 듣는다.
namespace rocks::world_fixture {

namespace {

ReplicatedActor::AwakeHook actorHook = nullptr;
void* actorUser = nullptr;
ReplicatedComponent::StartHook componentHook = nullptr;
void* componentUser = nullptr;
ReplicatedHook replicatedHook = nullptr;
void* replicatedUser = nullptr;

template <class T>
void TellReplicated(T& object) noexcept {
    if (replicatedHook != nullptr) {
        replicatedHook(object, ObjectTypeIdOf<T>(), replicatedUser);
    }
}

} // namespace

void SetReplicatedHook(ReplicatedHook hook, void* user) noexcept {
    replicatedHook = hook;
    replicatedUser = user;
}

void ReplicatedActor::OnScore() noexcept {
    TellReplicated(*this);
}

void ReplicatedComponent::OnCharge() noexcept {
    TellReplicated(*this);
}

void ReplicatedItem::OnCount() noexcept {
    TellReplicated(*this);
}

void ReplicatedActor::SetAwakeHook(AwakeHook hook, void* user) noexcept {
    actorHook = hook;
    actorUser = user;
}

Result<void> ReplicatedActor::OnAwake() noexcept {
    return actorHook != nullptr ? actorHook(*this, actorUser) : Result<void>::Success();
}

void ReplicatedComponent::SetStartHook(StartHook hook, void* user) noexcept {
    componentHook = hook;
    componentUser = user;
}

Result<void> ReplicatedComponent::OnRegister() noexcept {
    return componentHook != nullptr ? componentHook(*this, false, componentUser)
                                    : Result<void>::Success();
}

Result<void> ReplicatedComponent::OnAwake() noexcept {
    return componentHook != nullptr ? componentHook(*this, true, componentUser)
                                    : Result<void>::Success();
}

} // namespace rocks::world_fixture
