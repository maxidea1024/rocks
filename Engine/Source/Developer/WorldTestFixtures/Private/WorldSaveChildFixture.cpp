#include <WorldTestFixtures/WorldSaveChildFixture.h>

namespace rocks::world_fixture {

namespace {

WorldSaveMounted::AwakeHook mountedHook = nullptr;
void* mountedHookUser = nullptr;

} // namespace

void WorldSaveMounted::SetAwakeHook(AwakeHook hook, void* user) noexcept {
    mountedHook = hook;
    mountedHookUser = user;
}

Result<void> WorldSaveMounted::OnAwake() noexcept {
    coinsAtAwake = coins;
    return mountedHook != nullptr ? mountedHook(*this, mountedHookUser) : Result<void>::Success();
}

} // namespace rocks::world_fixture
