#include <WorldTestFixtures/RpcActorFixture.generated.h>

namespace rocks::world_fixture {

namespace {

RpcHook rpcHook = nullptr;
void* rpcHookUser = nullptr;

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

} // namespace rocks::world_fixture
