#include <WorldTestFixtures/RpcActorFixture.generated.h>

namespace rocks::world_fixture {

namespace {

RpcHook rpcHook = nullptr;
void* rpcHookUser = nullptr;
RpcMomentHook momentHook = nullptr;
void* momentHookUser = nullptr;

} // namespace

void SetRpcHook(RpcHook hook, void* user) noexcept {
    rpcHook = hook;
    rpcHookUser = user;
}

void CallRpcHook(Object& object) noexcept {
    if (rpcHook != nullptr) {
        rpcHook(object, rpcHookUser);
    }
}

void SetRpcMomentHook(RpcMomentHook hook, void* user) noexcept {
    momentHook = hook;
    momentHookUser = user;
}

void CallRpcMomentHook(RpcActor* actor, RpcComponent* component, RpcMoment moment) noexcept {
    if (momentHook != nullptr) {
        momentHook(actor, component, moment, momentHookUser);
    }
}

} // namespace rocks::world_fixture
