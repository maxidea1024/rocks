#include "WorldSaveTestSupport.h"

#include <Base/InitializerList.h>
#include <World/ActorObserver.h>
#include <World/PlacedNetActors.h>

// 저장과 복제가 만나는 자리의 시험이다(Docs/Design/SaveGame.ko.md 7.1절 SV-D34, 게임 네트워킹
// 6.50절).
namespace rocks::world_save_network_tests_file {

using namespace world_save_test;

namespace {

constexpr Guid ThirdEntity{0x57535645ull, 3};
constexpr Guid FourthEntity{0x57535645ull, 4};
const Vec3d LevelPlace(10.0, 0.0, 0.0);
const Vec3d MovedPlace(700.0, 0.0, 0.0);

LevelAdoptOptions MapOptions() noexcept {
    LevelAdoptOptions options;
    options.levelAsset = MapAsset;
    return options;
}

bool Replicate(World& world, ObjectHandle actor) noexcept {
    return world.With<Actor>(actor, [](Actor& value) noexcept { return value.SetReplicated(true); })
        .IsOk();
}

// 놓인 Actor를 알릴 때의 상태다.
struct PlacedWitness {
    static void Hear(void* context, World& world, const ActorNotice& notice) noexcept {
        auto& self = *static_cast<PlacedWitness*>(context);
        if (notice.kind != ActorNoticeKind::Placed) {
            return;
        }

        ++self.count;
        self.place = RootLocation(world, notice.actor);
        auto coins = world.With<WorldSaveCrate>(
            notice.actor, [](WorldSaveCrate& crate) noexcept { return crate.coins; });
        self.coins = coins ? coins.Value() : -1;
    }

    uint32 count = 0;
    int32 coins = -1;
    Vec3d place;
};

bool HasSaveFlag(const TypeSchema& schema, StringView name, bool& found) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (StringView(field.toolName.Data(), field.toolName.Size()) == name) {
            found = true;
            return (field.flags & static_cast<uint32>(FieldFlags::SaveGame)) != 0;
        }
    }

    return false;
}

} // namespace

// 상태는 서버가 갖는다. 클라이언트의 World에는 저장 관리자가 없다.
TEST(WorldSaveNetwork_OnlyTheServerKeepsState) {
    for (const bool authority : {true, false}) {
        SaveScene scene(authority ? 80 : 81, WorldKind::Game, authority);
        REQUIRE(scene.ready);
        CHECK((scene.save != nullptr) == authority);
        CHECK((scene.world->GetSaveSource() != nullptr) == authority);
    }
}

// 스트리밍으로 내려갔다 온 레벨도 전에 없앤 Actor를 클라이언트에 알릴 수 있다. 레벨에서부터 복제한
// 것은 명단의 빈 자리로, 게임이 복제를 켠 것은 따로, 복제한 적 없는 것은 어디에도 없다. 복제를
// 남기고 끊은 뒤에 없앤 것은 명단에서 파괴와 가려진다.
TEST(WorldSaveNetwork_RemembersDestroysClientsMustKnow) {
    SaveScene scene(82);
    REQUIRE(scene.ready && scene.save != nullptr);
    scene.world->SetKeepsPlacedNetActors(true);
    LevelBodyEncodeResult body(scene.allocator);
    REQUIRE(scene.Author(body, [](World& world, ObjectHandle level) noexcept {
        return Replicate(world, SpawnCrate(world, level, FirstEntity)) &&
               Replicate(world, SpawnCrate(world, level, FourthEntity)) &&
               !SpawnCrate(world, level, SecondEntity).IsNull() &&
               !SpawnCrate(world, level, ThirdEntity).IsNull();
    }));
    ObjectHandle level = scene.Load(body, MapOptions());
    REQUIRE(!level.IsNull());
    CHECK(scene.world->PlacedNetActors(level).Size() == 2);
    REQUIRE(Replicate(*scene.world, scene.Find(SecondEntity)));
    REQUIRE(scene.world->With<Actor>(scene.Find(FourthEntity), [](Actor& value) noexcept {
        return value.StopReplication(true);
    }));
    for (const Guid& entity : {FirstEntity, SecondEntity, ThirdEntity, FourthEntity}) {
        REQUIRE(scene.world->DestroyActor(scene.Find(entity)));
    }

    REQUIRE(scene.Frame());
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(scene.Unload(level));
        level = scene.Load(body, MapOptions());
        REQUIRE(!level.IsNull() && scene.Frame());
        for (const Guid& entity : {FirstEntity, SecondEntity, ThirdEntity, FourthEntity}) {
            CHECK(scene.save->IsActorRemoved(entity) && scene.Find(entity).IsNull());
        }

        const PlacedNetActor* placed = scene.world->FindPlacedNetActor(level, FirstEntity);
        REQUIRE(placed != nullptr);
        CHECK(placed->actor.IsNull() && !placed->keptOnClients);
        const PlacedNetActor* kept = scene.world->FindPlacedNetActor(level, FourthEntity);
        REQUIRE(kept != nullptr);
        CHECK(kept->actor.IsNull() && kept->keptOnClients);
        CHECK(scene.world->PlacedNetActors(level).Size() == 2);
        const Span<const Guid> removed = scene.world->RemovedNetActors(level);
        CHECK(removed.Size() == 1 && removed[0] == SecondEntity);
    }
}

// Placed를 알릴 때 저장한 필드 값은 이미 쓰였고 자리는 아직 레벨이 준 것이다. 되살린 것은 명단에
// 표시된다.
TEST(WorldSaveNetwork_PlacedNoticeSeesSavedValues) {
    SaveScene scene(83);
    REQUIRE(scene.ready && scene.save != nullptr);
    scene.world->SetKeepsPlacedNetActors(true);
    LevelBodyEncodeResult body(scene.allocator);
    REQUIRE(scene.Author(body, [](World& world, ObjectHandle level) noexcept {
        const ObjectHandle actor = SpawnCrate(world, level, FirstEntity);
        return !AddBatteryRoot(world, actor, 1, LevelPlace).IsNull() && Replicate(world, actor);
    }));
    PlacedWitness witness;
    REQUIRE(scene.world->AddActorObserver(&PlacedWitness::Hear, &witness));
    ObjectHandle level = scene.Load(body, MapOptions());
    REQUIRE(!level.IsNull());
    CHECK(witness.count == 1 && witness.coins == LevelCoins && witness.place == LevelPlace);
    const PlacedNetActor* placed = scene.world->FindPlacedNetActor(level, FirstEntity);
    REQUIRE(placed != nullptr);
    CHECK(!placed->restored);

    REQUIRE(scene.SetCoins(FirstEntity, ChangedCoins));
    REQUIRE(MoveRoot(*scene.world, scene.Find(FirstEntity), MovedPlace));
    REQUIRE(scene.Unload(level));
    level = scene.Load(body, MapOptions());
    REQUIRE(!level.IsNull());
    CHECK(witness.count == 2 && witness.coins == ChangedCoins && witness.place == LevelPlace);
    CHECK(RootLocation(*scene.world, scene.Find(FirstEntity)) == MovedPlace);
    placed = scene.world->FindPlacedNetActor(level, FirstEntity);
    REQUIRE(placed != nullptr);
    CHECK(placed->restored);
    REQUIRE(scene.world->RemoveActorObserver(&PlacedWitness::Hear, &witness));
}

// 복제 설정은 저장하지 않는다. 저장하면 되살린 뒤의 명단이 클라이언트와 달라진다.
TEST(WorldSaveNetwork_ReplicationSettingsAreNotSaved) {
    bool found[3] = {};
    CHECK(!HasSaveFlag(GeneratedType<Actor>::Schema(), "replication", found[0]));
    CHECK(!HasSaveFlag(GeneratedType<Component>::Schema(), "replicated", found[1]));
    CHECK(!HasSaveFlag(GeneratedType<SceneComponent>::Schema(), "replicateTransform", found[2]));
    CHECK(found[0] && found[1] && found[2]);
}

} // namespace rocks::world_save_network_tests_file
