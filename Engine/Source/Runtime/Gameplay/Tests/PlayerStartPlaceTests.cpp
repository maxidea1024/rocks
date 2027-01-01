// 빈 시작 위치를 고르는 시험이다(Docs/Design/EngineRuntime 19.2절 ERD277·ERD278): 빈자리, 옮길 수
// 있는 자리, 막힌 자리의 차례, 이름이 후보를 줄이는 것, 시작 위치의 크기, 구경만 하는 플레이어,
// 견본이 남지 않는 것, 시작 위치가 없을 때.
#include "CharacterMovementTestSupport.h"

#include <Gameplay/Controller.h>
#include <Gameplay/GameDirector.h>
#include <Gameplay/GameState.generated.h>
#include <Gameplay/GameState.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/Pawn.h>

using namespace rocks;
namespace player_start_place_tests_file {

using namespace character_movement_test_support;

namespace {

// 캐릭터를 기본 Pawn으로 쓰는 Director다.
class CharacterDirector final : public GameDirector {
    ROCKS_NATIVE_TYPE(CharacterDirector, GameDirector, 0x2c9d41f7e80b5a36ull, 0x8f16b3a5d27c9e04ull)

public:
    explicit CharacterDirector(Allocator& allocator) noexcept : GameDirector(allocator) {
        defaultPawnType = ObjectTypeIdOf<Character>();
    }
};

// PlayerState를 만드는 Controller다.
class StatefulController final : public Controller {
    ROCKS_NATIVE_TYPE(StatefulController, Controller, 0x71d3a96be24c5f08ull, 0xb2049ce7516fd83aull)

public:
    explicit StatefulController(Allocator& allocator) noexcept : Controller(allocator) {
        wantsPlayerState = true;
    }
};

Result<void> RegisterPlaceTypes(TypeRegistry& types) noexcept {
    if (auto registered = RegisterTestTypes(types); !registered) {
        return registered;
    }

    if (auto controller = RegisterNativeClass<StatefulController>(types); !controller) {
        return Result<void>::Failure(controller.Error());
    }

    auto director = RegisterNativeClass<CharacterDirector>(types);
    return director ? Result<void>::Success() : Result<void>::Failure(director.Error());
}

// 시작 위치의 높이다(바닥과 닿지 않는다).
constexpr double StartHeight = 200.0;
constexpr double StartSpacing = 1000.0;
// 캐릭터 capsule과 겹치는 기둥의 반폭이다.
constexpr double PillarHalf = 40.0;
constexpr double PlaceTolerance = 1.0; // cm

struct StartGame {
    StartGame() noexcept : fixture(true) {
        fixture.game.defaultDirectorType = ObjectTypeIdOf<CharacterDirector>();
        // 로컬 플레이어가 스스로 Pawn을 만들지 않게 한다.
        fixture.game.netMode = NetMode::DedicatedServer;
        fixture.config.registerTypes = &RegisterPlaceTypes;
        started = fixture.Start().IsOk();
    }

    World& Get() noexcept {
        return fixture.Current();
    }

    ObjectHandle Director() noexcept {
        return Get().GetSubsystem<GameplayWorldSubsystem>()->Director();
    }

    static Vec3d PlaceOf(uint32 index) noexcept {
        return Vec3d(StartSpacing * (index + 1), 0.0, StartHeight);
    }

    ObjectHandle AddStart(uint32 index, const char* tag = "", double scale = 1.0) noexcept {
        auto start = Get().SpawnActor<PlayerStart>(SpawnParams::At(
            Transform(Quatd::Identity(), PlaceOf(index), Vec3d(scale, scale, scale))));
        if (!start) {
            return {};
        }

        CHECK(Get().With<PlayerStart>(start.Value(), [tag](PlayerStart& value) noexcept {
            return value.SetPlayerStartTag(tag);
        }));
        return start.Value();
    }

    ObjectHandle Find(const char* name = "", ObjectHandle controller = {}) noexcept {
        auto found = Get().With<GameDirector>(Director(), [&](GameDirector& director) noexcept {
            return director.FindPlayerStart(controller, name);
        });
        CHECK(found);
        return found ? found.Value() : ObjectHandle{};
    }

    Result<ObjectHandle> SpawnPawn(ObjectHandle start) noexcept {
        return Get().With<GameDirector>(Director(), [&](GameDirector& director) noexcept {
            return director.SpawnDefaultPawnFor({}, start);
        });
    }

    // 살짝 걸쳐 옮길 수 있게 막는다.
    ObjectHandle Graze(uint32 index) noexcept {
        const double reach = Character::DefaultCapsuleRadius + PillarHalf - 5.0;
        return fixture.Block(PlaceOf(index) + Vec3d(reach, 0.0, 0.0),
                             Vec3d(PillarHalf, PillarHalf, PillarHalf));
    }

    // 사방이 좁아 옮길 수도 없게 막는다.
    void Seal(uint32 index) noexcept {
        const double reach = Character::DefaultCapsuleRadius + PillarHalf;
        const Vec3d tall(PillarHalf, 400.0, 400.0);
        CHECK(!fixture.Block(PlaceOf(index) + Vec3d(reach - 6.0, 0.0, 0.0), tall).IsNull());
        CHECK(!fixture.Block(PlaceOf(index) - Vec3d(reach - 14.0, 0.0, 0.0), tall).IsNull());
    }

    Fixture fixture;
    bool started = false;
};

usize ActorCount(World& world) noexcept {
    usize count = 0;
    world.ForEachActor([&](ObjectHandle) noexcept { ++count; });
    return count;
}

} // namespace

// Spawn 순번 차례로 빈자리를 고른다. 앞 사람이 선 자리는 건너뛴다. 견본은 남지 않는다.
TEST(PlayerStart_GivesEveryoneAFreePlace) {
    StartGame game;
    REQUIRE(game.started);
    ObjectHandle starts[3];
    for (uint32 index = 0; index < 3; ++index) {
        starts[index] = game.AddStart(index);
        REQUIRE(!starts[index].IsNull());
    }

    for (uint32 index = 0; index < 3; ++index) {
        const usize before = ActorCount(game.Get());
        const ObjectHandle start = game.Find();
        CHECK(start == starts[index]);
        game.fixture.Frames(1);
        CHECK(ActorCount(game.Get()) == before);
        const auto pawn = game.SpawnPawn(start);
        REQUIRE(pawn);
        const Vec3d location = LocationOf(game.Get(), pawn.Value());
        CHECK(Near(location.x, StartGame::PlaceOf(index).x, PlaceTolerance));
    }
}

// 빈자리, 옮길 수 있는 자리, 아무것이나의 차례다. 이름이 맞으면 막혀 있어도 그것이다.
TEST(PlayerStart_PrefersFreeThenAdjustable) {
    StartGame game;
    REQUIRE(game.started);
    const ObjectHandle sealed = game.AddStart(0, "sealed");
    const ObjectHandle grazed = game.AddStart(1);
    const ObjectHandle free = game.AddStart(2);
    REQUIRE((!sealed.IsNull() && !grazed.IsNull() && !free.IsNull()));
    game.Seal(0);
    REQUIRE(!game.Graze(1).IsNull());
    CHECK(game.Find() == free);
    CHECK(game.Find("sealed") == sealed);

    REQUIRE(game.Get().DestroyActor(free));
    CHECK(game.Find() == grazed);
    const auto pawn = game.SpawnPawn(grazed);
    REQUIRE(pawn);
    CHECK(!Near(LocationOf(game.Get(), pawn.Value()).x, StartGame::PlaceOf(1).x, PlaceTolerance));

    // Pawn이 있는 Controller는 그것을 다시 쓰므로 겹침을 보지 않는다.
    const auto controller = game.Get().SpawnActor<Controller>();
    REQUIRE(controller);
    REQUIRE(game.Get().With<Controller>(controller.Value(), [&](Controller& value) noexcept {
        return value.Possess(pawn.Value());
    }));
    CHECK(game.Find("", controller.Value()) == sealed);

    REQUIRE(game.Get().DestroyActor(grazed));
    CHECK(game.Find() == sealed);
    const auto refused = game.SpawnPawn(sealed);
    CHECK(!refused && refused.Error() == ErrorCode::NotFound);
}

// 이름은 후보를 줄인다. 같은 이름 가운데 빈자리를 고르고, 이름이 다른 빈자리는 보지 않는다.
TEST(PlayerStart_NameNarrowsTheChoice) {
    StartGame game;
    REQUIRE(game.started);
    const ObjectHandle other = game.AddStart(0);
    const ObjectHandle grazed = game.AddStart(1, "red");
    const ObjectHandle free = game.AddStart(2, "red");
    REQUIRE((!other.IsNull() && !grazed.IsNull() && !free.IsNull()));
    REQUIRE(!game.Graze(1).IsNull());
    CHECK(game.Find() == other);
    CHECK(game.Find("red") == free);
    REQUIRE(!game.Graze(2).IsNull());
    CHECK(game.Find("red") == grazed);
    // 맞는 이름이 없으면 모두가 후보다.
    CHECK(game.Find("blue") == other);
}

// Pawn의 크기는 시작 위치를 따르므로 커진 몸으로 본다.
TEST(PlayerStart_UsesTheStartScale) {
    constexpr double Scale = 2.0;
    StartGame game;
    REQUIRE(game.started);
    const ObjectHandle scaled = game.AddStart(0, "", Scale);
    const ObjectHandle plain = game.AddStart(1);
    REQUIRE((!scaled.IsNull() && !plain.IsNull()));
    CHECK(game.Find() == scaled);
    // 원래 크기라면 닿지 않는다.
    const double reach = 1.5 * Character::DefaultCapsuleRadius + PillarHalf;
    for (uint32 index = 0; index < 2; ++index) {
        REQUIRE(!game.fixture
                     .Block(StartGame::PlaceOf(index) + Vec3d(reach, 0.0, 0.0),
                            Vec3d(PillarHalf, PillarHalf, PillarHalf))
                     .IsNull());
    }

    CHECK(game.Find() == plain);
}

// 구경만 하는 플레이어에게는 Pawn을 만들지 않으므로 겹침을 보지 않는다.
TEST(PlayerStart_SpectatorsIgnoreOverlap) {
    StartGame game;
    REQUIRE(game.started);
    const ObjectHandle grazed = game.AddStart(0);
    const ObjectHandle free = game.AddStart(1);
    REQUIRE((!grazed.IsNull() && !free.IsNull()));
    REQUIRE(!game.Graze(0).IsNull());
    const auto controller = game.Get().SpawnActor<StatefulController>();
    REQUIRE(controller);
    CHECK(game.Find("", controller.Value()) == free);
    const auto state = game.Get().With<Controller>(
        controller.Value(), [](Controller& value) noexcept { return value.PlayerStateHandle(); });
    REQUIRE((state && !state.Value().IsNull()));
    REQUIRE(game.Get().With<PlayerState>(
        state.Value(), [](PlayerState& value) noexcept { value.SetIsOnlySpectator(true); }));
    CHECK(game.Find("", controller.Value()) == grazed);
}

// 시작 위치가 없으면 원점이 막혀 있어도 만든다.
TEST(PlayerStart_BlockedOriginStillGetsAPawn) {
    StartGame game;
    REQUIRE(game.started);
    const double reach = Character::DefaultCapsuleRadius + PillarHalf;
    const Vec3d tall(PillarHalf, 400.0, 400.0);
    REQUIRE(!game.fixture.Block(Vec3d(reach - 6.0, 0.0, 0.0), tall).IsNull());
    REQUIRE(!game.fixture.Block(Vec3d(-(reach - 14.0), 0.0, 0.0), tall).IsNull());
    CHECK(game.Find().IsNull());
    const auto pawn = game.SpawnPawn({});
    REQUIRE(pawn);
    CHECK(LocationOf(game.Get(), pawn.Value()).Length() < PlaceTolerance);
}

} // namespace player_start_place_tests_file
