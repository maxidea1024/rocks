#include <WorldTestFixtures/ReplicaDefaultsFixture.generated.h>

#include <Base/Compiler.h>

// 접속 해시 시험 대상의 처음 값이다(Docs/Design/GameNetworking 6.70절).
namespace rocks::world_fixture {

namespace {

ReplicaDefaults replicaDefaults;

} // namespace

void SetReplicaDefaults(const ReplicaDefaults& defaults) noexcept {
    replicaDefaults = defaults;
}

ReplicaDefaultsPart::ReplicaDefaultsPart(Allocator& allocator) noexcept
    : SceneComponent(allocator), boost(replicaDefaults.partBoost) {
}

ReplicaDefaultsActor::ReplicaDefaultsActor(Allocator& allocator) noexcept
    : Actor(allocator), level(replicaDefaults.level) {
    PrimaryReplication().filter = NetFilterKind::Always;
    replicaDefaults.level += replicaDefaults.levelStep;
#if ROCKS_WITH_EDITOR_DATA
    note = replicaDefaults.note;
#endif
}

Result<void>
ReplicaDefaultsActor::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    auto given = context.With(&ReplicaDefaultsActor::part, [](ReplicaDefaultsPart& value) noexcept {
        value.boost = replicaDefaults.boost;
        return value.SetRelativeLocation(Vec3d(0.0, 0.0, replicaDefaults.partHeight));
    });
    return given && replicaDefaults.refusal != ErrorCode::None
               ? Result<void>::Failure(replicaDefaults.refusal)
               : Move(given);
}

} // namespace rocks::world_fixture
