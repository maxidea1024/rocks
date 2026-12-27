#include <WorldTestFixtures/ReplicaDefaultsFixture.generated.h>

// 접속 해시 시험 대상의 처음 값이다(Docs/Design/GameNetworking 6.70절).
namespace rocks::world_fixture {

namespace {

ReplicaDefaults replicaDefaults;

} // namespace

void SetReplicaDefaults(const ReplicaDefaults& defaults) noexcept {
    replicaDefaults = defaults;
}

ReplicaDefaultsActor::ReplicaDefaultsActor(Allocator& allocator) noexcept
    : Actor(allocator), level(replicaDefaults.level) {
    replicaDefaults.level += replicaDefaults.levelStep;
#if ROCKS_WITH_EDITOR_DATA
    note = replicaDefaults.note;
#endif
}

Result<void>
ReplicaDefaultsActor::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    if (replicaDefaults.refusal != ErrorCode::None) {
        return Result<void>::Failure(replicaDefaults.refusal);
    }

    return context.With(&ReplicaDefaultsActor::part, [](ReplicaDefaultsPart& value) noexcept {
        value.boost = replicaDefaults.boost;
        return value.SetRelativeLocation(Vec3d(0.0, 0.0, replicaDefaults.partHeight));
    });
}

} // namespace rocks::world_fixture
