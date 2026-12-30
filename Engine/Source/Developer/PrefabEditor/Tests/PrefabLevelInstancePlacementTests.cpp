#include <Base/InitializerList.h>
#include <ContentHashing/DeriveGuid.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabPlacement.h>
#include <Prefab/PrefabSpawn.h>
#include <World/World.h>
#include "PrefabOpenTestScene.h"
#include "PrefabUnpackOneLevelTestScene.h"

// 바깥 레벨에 구운 레벨 인스턴스의 안쪽 prefab 배치 시험이다(Docs/Design/WorldStreaming 3.8절 9):
// PrefabPlacement::levelInstanceGuid를 적은 배치는 레벨 인스턴스 Guid가 없는 Level에 놓아도 별도
// Level로 읽었을 때와 같은 Entity ID·추적 열쇠를 갖고, 같은 안쪽 배치를 두 번 놓아도 부딪치지
// 않는다.
namespace rocks::prefab_level_instance_placement_tests_file {

using namespace prefab_placement_test;
using namespace prefab_placement_test::one_level_test;
// 에디터 패키지 시험의 같은 이름과 겹친다.
using prefab_placement_test::save_test::SaveScene;

namespace {

// 서로를 가리키는 SaveActor 둘을 담은 prefab이다.
constexpr uint64 PairId = 5795;
constexpr const char* PairPath = "/Game/Prefabs/LevelInstancePair";
// 구운 레벨 인스턴스 Guid 둘이다.
constexpr Guid FirstEmbedded{0x454d4245ull, 1};
constexpr Guid SecondEmbedded{0x454d4245ull, 2};

// Pair의 두 노드다(first의 target이 second를 가리킨다).
struct PairNodes {
    Guid first;
    Guid second;
};

bool AuthorPair(SaveScene& save, PairNodes& out) noexcept {
    if (!save.NewPrefab(PairId, PairPath)) {
        return false;
    }

    World& world = *save.side.world;
    const ObjectHandle pair[] = {save.Spawn<SaveActor>(), save.Spawn<SaveActor>()};
    out.first = EntityOf(world, pair[0]);
    out.second = EntityOf(world, pair[1]);
    if (!world.With<SaveActor>(
            pair[0], [&](SaveActor& value) noexcept { value.target.entity = out.second; })) {
        return false;
    }

    if (!save.Save(MakePrefabBodySaveInput(pair), PairId)) {
        return false;
    }

    return world.DestroyActor(pair[0]).IsOk() && world.DestroyActor(pair[1]).IsOk() &&
           world.Settle().IsOk();
}

// Pair 배치 하나다.
bool FillPair(PrefabPlacement& placement, const Guid& levelInstance) noexcept {
    placement.instanceGuid = OneLevelFirst;
    placement.levelInstanceGuid = levelInstance;
    placement.transform = At(FirstX, 0.0, 0.0);
    return placement.prefab.TryAssign(FixedId(PairId), StringView()).IsOk();
}

// 별도 Level로 읽었을 때 node의 World 안 Entity ID다.
Guid StandaloneEntity(const Guid& levelInstance, const Guid& node) noexcept {
    return DeriveGuid(World::LevelInstanceEntityDomain, levelInstance,
                      PrefabInstanceEntity(OneLevelFirst, {}, node));
}

} // namespace

// 구운 배치와 Standalone 배치의 World 안 Entity ID·추적 열쇠가 같은 식에서 나온다. 펼친 노드끼리의
// SoftEntityId도 유도한 값을 가리킨다(이 Level에는 레벨 인스턴스 Guid가 없어 값 그대로 풀린다).
TEST(PrefabLevelInstancePlacement_MatchesStandaloneEntities) {
    SaveScene save("prefab-level-instance-placement");
    REQUIRE(save.ready);
    PairNodes nodes;
    REQUIRE(AuthorPair(save, nodes));
    const ObjectHandle host = OneLevelAdoptHost(save);
    REQUIRE(!host.IsNull());
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    Allocator& allocator = save.scene.env.allocator;

    // Standalone: 레벨 인스턴스 Level에 놓는다.
    PrefabPlacement standalone(allocator);
    REQUIRE(FillPair(standalone, Guid{}));
    auto separate = SpawnPrefabPlacement(*save.side.placements, host, standalone);
    REQUIRE(separate);
    const ObjectHandle separateFirst = OneLevelBodyOf(prefabs, separate.Value(), nodes.first);
    CHECK(world.FindActorByEntityId(StandaloneEntity(OneLevelHostInstance, nodes.first)) ==
          separateFirst);

    // 구운 배치: 같은 배치를 레벨 인스턴스 Guid가 없는 Level에 놓는다.
    PrefabPlacement embedded(allocator);
    REQUIRE(FillPair(embedded, FirstEmbedded));
    auto placed = SpawnPrefabPlacement(*save.side.placements, save.side.level, embedded);
    REQUIRE(placed);
    CHECK(prefabs.FindInstanceByGuid(PrefabInstanceKey(FirstEmbedded, OneLevelFirst)) ==
          placed.Value());
    const PrefabInstanceRecord* record = prefabs.FindInstance(placed.Value());
    REQUIRE(record != nullptr);
    CHECK(record->instanceGuid == OneLevelFirst);
    CHECK(record->levelInstanceGuid == FirstEmbedded);

    const ObjectHandle first = OneLevelBodyOf(prefabs, placed.Value(), nodes.first);
    const ObjectHandle second = OneLevelBodyOf(prefabs, placed.Value(), nodes.second);
    REQUIRE(!first.IsNull() && !second.IsNull());
    const Guid firstEntity = StandaloneEntity(FirstEmbedded, nodes.first);
    const Guid secondEntity = StandaloneEntity(FirstEmbedded, nodes.second);
    CHECK(world.FindActorByEntityId(firstEntity) == first);
    CHECK(world.FindActorByEntityId(secondEntity) == second);
    CHECK(EntityOf(world, first) == firstEntity);
    CHECK(SoftEntityOf(world, first) == secondEntity);
}

// 같은 안쪽 배치를 레벨 인스턴스 둘 몫으로 한 Level에 놓아도 따로 산다. 같은 레벨 인스턴스 Guid로
// 다시 놓으면 AlreadyExists다.
TEST(PrefabLevelInstancePlacement_TwoInstancesShareLevel) {
    SaveScene save("prefab-level-instance-placement-twice");
    REQUIRE(save.ready);
    PairNodes nodes;
    REQUIRE(AuthorPair(save, nodes));
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    Allocator& allocator = save.scene.env.allocator;
    const usize before = prefabs.InstanceCount();

    PrefabInstanceId ids[2];
    const Guid owners[] = {FirstEmbedded, SecondEmbedded};
    for (usize index = 0; index < 2; ++index) {
        PrefabPlacement placement(allocator);
        REQUIRE(FillPair(placement, owners[index]));
        auto placed = SpawnPrefabPlacement(*save.side.placements, save.side.level, placement);
        REQUIRE(placed);
        ids[index] = placed.Value();
    }

    CHECK(prefabs.InstanceCount() == before + 2);
    CHECK(!(ids[0] == ids[1]));
    for (usize index = 0; index < 2; ++index) {
        const ObjectHandle first = OneLevelBodyOf(prefabs, ids[index], nodes.first);
        REQUIRE(!first.IsNull());
        CHECK(world.FindActorByEntityId(StandaloneEntity(owners[index], nodes.first)) == first);
        CHECK(SoftEntityOf(world, first) == StandaloneEntity(owners[index], nodes.second));
    }

    PrefabPlacement repeated(allocator);
    REQUIRE(FillPair(repeated, FirstEmbedded));
    auto again = SpawnPrefabPlacement(*save.side.placements, save.side.level, repeated);
    REQUIRE(!again);
    CHECK(again.Error() == ErrorCode::AlreadyExists);
    CHECK(prefabs.InstanceCount() == before + 2);

    // 하나를 지워도 다른 하나는 남는다.
    REQUIRE(OneLevelDestroyInstance(save, ids[0]));
    CHECK(prefabs.InstanceCount() == before + 1);
    CHECK(!OneLevelBodyOf(prefabs, ids[1], nodes.first).IsNull());
}

// 소유 Level이 이미 레벨 인스턴스면 두 번 유도하지 않고 거부한다.
TEST(PrefabLevelInstancePlacement_RefusesLevelInstanceLevel) {
    SaveScene save("prefab-level-instance-placement-nested");
    REQUIRE(save.ready);
    PairNodes nodes;
    REQUIRE(AuthorPair(save, nodes));
    const ObjectHandle host = OneLevelAdoptHost(save);
    REQUIRE(!host.IsNull());
    const usize before = save.side.prefabs->InstanceCount();
    PrefabPlacement placement(save.scene.env.allocator);
    REQUIRE(FillPair(placement, FirstEmbedded));
    auto placed = SpawnPrefabPlacement(*save.side.placements, host, placement);
    REQUIRE(!placed);
    CHECK(placed.Error() == ErrorCode::InvalidArgument);
    CHECK(save.side.prefabs->InstanceCount() == before);
}

} // namespace rocks::prefab_level_instance_placement_tests_file
