#include <WorldTestFixtures/PrefabFixture.generated.h>

// 프리팹 spawn 시험 대상의 깨우기 hook이다(Docs/Design/Prefab/09-Pf3Spawn.ko.md 12.9절).
namespace rocks::world_fixture {

namespace {

// 시험이 건 hook과 상태다.
PrefabHookActor::AwakeHook awakeHook = nullptr;
void* awakeUser = nullptr;

} // namespace

void PrefabHookActor::SetAwakeHook(AwakeHook hook, void* user) noexcept {
    awakeHook = hook;
    awakeUser = user;
}

Result<void> PrefabHookActor::OnAwake() noexcept {
    // hook이 먼저다(hook이 failAwake를 켜 이 Actor만 실패시킬 수 있다).
    if (awakeHook != nullptr) {
        awakeHook(*this, awakeUser);
    }

    if (failAwake) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

} // namespace rocks::world_fixture
