#include "../../ModularGameplay/Tests/ActorExtensionTestSupport.h"
#include "GameFeatureGameScene.h"
#include "GameFeatureLogCapture.h"

#include <Base/InitializerList.h>
#include <GameFeatures/GameFeatureActionAddComponents.generated.h>
#include <GameFeatures/GameFeatureActionAddComponents.h>
#include <Gameplay/Components/PawnComponent.generated.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>

// 컴포넌트를 붙이는 action의 시험이다(Docs/Design/ModularGameplay 5.6·6.8절). 항목은 쿠킹한 데이터
// 에셋에서 읽는다.
using namespace rocks;

namespace game_feature_components_tests_file {

using game_feature_test::FeatureGame;
using game_feature_test::FeatureScene;
using game_feature_test::GameFeatureLogs;
using namespace test::actor_extension;
using State = GameFeatureState;

namespace {

template <class Receiver, class Requested>
GameFeatureComponentEntry
Entry(bool onClient = true, bool onServer = true,
      ComponentRequestFlags flags = ComponentRequestFlags::None) noexcept {
    GameFeatureComponentEntry entry;
    entry.actorClass = ClassRef<Actor>(ObjectTypeIdOf<Receiver>());
    entry.componentClass = ClassRef<Component>(ObjectTypeIdOf<Requested>());
    entry.onClient = onClient;
    entry.onServer = onServer;
    entry.flags = flags;
    return entry;
}

// 클라이언트 World는 서버의 시작을 받아야 시작한다.
bool Play(FeatureGame& game) noexcept {
    if (game.Current().State() != WorldState::Playing) {
        auto* const gameplay = game.Current().GetSubsystem<GameplayWorldSubsystem>();
        if (gameplay == nullptr) {
            return false;
        }

        gameplay->RequestReplicatedBeginPlay();
    }

    return game.Frame(2);
}

// 양쪽·클라이언트·서버에만 붙는 컴포넌트의 수를 자리마다 적는다("111"이면 하나씩).
uint32 Sides(FeatureGame& game, ObjectHandle hero) noexcept {
    return game.Count<SinglePart>(hero) * 100 + game.Count<Part>(hero) * 10 +
           game.Count<ExtraPart>(hero);
}

constexpr uint32 BothSides = 111;
constexpr uint32 ClientSide = 110;
constexpr uint32 ServerSide = 101;

bool AddSides(FeatureGame& game) noexcept {
    const GameFeatureComponentEntry entries[] = {Entry<HeroActor, SinglePart>(),
                                                 Entry<HeroActor, Part>(true, false),
                                                 Entry<HeroActor, ExtraPart>(false, true)};
    return game.Add("Fish", "", "", "Active") != nullptr && game.AddComponents("Fish", entries);
}

// 검사 결과가 expected인지다. 비면 문제가 없어야 한다.
bool Says(std::initializer_list<GameFeatureComponentEntry> entries, StringView expected) noexcept {
    asset_test::AssetEnv env;
    Allocator& allocator = env.allocator;
    GameFeatureActionAddComponents action(allocator);
    for (const GameFeatureComponentEntry& entry : entries) {
        CHECK(action.components.TryPushBack(entry));
    }

    StringBuilder<256> problem(allocator);
    const auto valid = action.Validate(*env.target, problem);
    const bool same =
        problem.View() == expected &&
        (expected.IsEmpty() ? valid.IsOk() : !valid && valid.Error() == ErrorCode::InvalidArgument);
    if (!same) {
        printf("  %.*s\n", static_cast<int>(problem.View().ByteCount()), problem.View().Data());
    }

    return same;
}

} // namespace

// 켜면 있던 Actor와 새 Actor에 붙고, 끄면 떨어지고, 다시 켜면 다시 붙는다.
TEST(GameFeatureComponents_FollowTheFeature) {
    FeatureGame game("componentsfollow");
    const GameFeatureComponentEntry entries[] = {Entry<HeroActor, Part>(),
                                                 Entry<CartActor, ExtraPart>()};
    REQUIRE(game.Add("Fish", "", "") != nullptr && game.AddComponents("Fish", entries));
    REQUIRE(game.Start({.play = true}));
    const ObjectHandle hero = game.Spawn<SquireActor>();
    const ObjectHandle cart = game.Spawn<CartActor>();
    const ObjectHandle rock = game.Spawn<RockActor>();
    REQUIRE(!hero.IsNull() && !cart.IsNull() && !rock.IsNull());
    CHECK(game.Count<Component>(hero) == 0);
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(game.Reach("Fish", State::Active));
        CHECK(game.Count<Part>(hero) == 1 && game.Count<ExtraPart>(hero) == 0);
        CHECK(game.Count<ExtraPart>(cart) == 1 && game.Count<Part>(cart) == 0);
        CHECK(game.Count<Component>(rock) == 0);
        const ObjectHandle late = game.Spawn<HeroActor>();
        CHECK(!late.IsNull() && game.Count<Part>(late) == 1);
        REQUIRE(game.Reach("Fish", State::Loaded));
        CHECK(game.Count<Component>(hero) == 0 && game.Count<Component>(cart) == 0 &&
              game.Count<Component>(late) == 0);
    }
}

// 시작 때 켜는 기능의 컴포넌트는 맵의 Actor가 처음부터 갖는다.
TEST(GameFeatureComponents_FirstMapHasThem) {
    FeatureGame game("componentsfirst");
    const GameFeatureComponentEntry entry = Entry<HeroActor, Part>();
    REQUIRE(game.Add("Fish", "", "", "Active") != nullptr &&
            game.AddComponents("Fish", Span<const GameFeatureComponentEntry>(&entry, 1)));
    uint32 maps = 0;
    game.Populate([&maps](World& world) noexcept {
        const auto hero = world.SpawnActor(ObjectTypeIdOf<HeroActor>());
        CHECK(hero && CountComponents(world, hero.Value(), ObjectTypeIdOf<Part>()) == 1);
        ++maps;
    });
    REQUIRE(game.Start({.play = true}));
    CHECK(maps == 1);
    REQUIRE(game.OpenNext());
    CHECK(maps == 2);
}

// 네 가지 네트워크 모드마다 자기 쪽 항목만 붙는다.
TEST(GameFeatureComponents_EveryNetMode) {
    struct Case {
        NetMode mode;
        uint32 expected;
    };

    for (const Case& item :
         {Case{NetMode::Standalone, BothSides}, Case{NetMode::ListenServer, BothSides},
          Case{NetMode::DedicatedServer, ServerSide}, Case{NetMode::Client, ClientSide}}) {
        FeatureGame game("componentsmode");
        REQUIRE(AddSides(game));
        game.game.netMode = item.mode;
        REQUIRE(game.Start({.play = true}) && Play(game));
        const ObjectHandle hero = game.Spawn<HeroActor>();
        REQUIRE(!hero.IsNull());
        CHECK(Sides(game, hero) == item.expected);
    }
}

// 맵을 바꾸며 모드가 바뀌면 필요한 것만 더하고 뺀다. 계속 필요한 요청은 그대로다.
TEST(GameFeatureComponents_NetModeChange) {
    FeatureGame game("componentschange");
    REQUIRE(AddSides(game) && game.Start({.play = true}));
    const NetMode modes[] = {NetMode::Client, NetMode::Client, NetMode::Standalone};
    for (const NetMode mode : modes) {
        REQUIRE(game.OpenNext(mode) && Play(game));
        const ObjectHandle hero = game.Spawn<HeroActor>();
        REQUIRE(!hero.IsNull());
        CHECK(Sides(game, hero) == (mode == NetMode::Client ? ClientSide : BothSides));
        // 끄면 바뀐 모드에서 넣은 것까지 떨어진다.
        REQUIRE(game.Reach("Fish", State::Loaded));
        CHECK(Sides(game, hero) == 0);
        REQUIRE(game.Reach("Fish", State::Active));
        CHECK(Sides(game, hero) == (mode == NetMode::Client ? ClientSide : BothSides));
    }
}

// flags가 데이터에서 요청까지 간다.
TEST(GameFeatureComponents_FlagsReachTheRequest) {
    FeatureGame game("componentsflags");
    const GameFeatureComponentEntry entries[] = {
        Entry<HeroActor, Part>(true, true, ComponentRequestFlags::AddUnique)};
    REQUIRE(game.Add("Fish", "", "") != nullptr && game.AddComponents("Fish", entries));
    REQUIRE(game.Start({.play = true}));
    HeroActor::prepare = [](HeroActor& hero) noexcept {
        auto added = hero.GetWorld().AddComponent<SpecialPart>(hero.Handle());
        return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    };
    const ObjectHandle equipped = game.Spawn<HeroActor>();
    HeroActor::prepare = nullptr;
    const ObjectHandle plain = game.Spawn<HeroActor>();
    REQUIRE(!equipped.IsNull() && !plain.IsNull());
    REQUIRE(game.Reach("Fish", State::Active));
    CHECK(game.Count<Part>(equipped) == 1 && game.Count<SpecialPart>(equipped) == 1);
    CHECK(game.Count<Part>(plain) == 1 && game.Count<SpecialPart>(plain) == 0);
}

// 두 기능이 같은 컴포넌트를 붙이면 하나이고, 둘 다 꺼져야 떨어진다.
TEST(GameFeatureComponents_SharedByTwoFeatures) {
    FeatureGame game("componentsshared");
    const GameFeatureComponentEntry entry = Entry<HeroActor, Part>();
    const Span<const GameFeatureComponentEntry> entries(&entry, 1);
    REQUIRE(game.Add("Fish", "", "") != nullptr && game.AddComponents("Fish", entries));
    REQUIRE(game.Add("Rain", "", "") != nullptr && game.AddComponents("Rain", entries));
    REQUIRE(game.Start({.play = true}));
    const ObjectHandle hero = game.Spawn<HeroActor>();
    REQUIRE(game.Reach("Fish", State::Active) && game.Reach("Rain", State::Active));
    CHECK(game.Count<Part>(hero) == 1);
    REQUIRE(game.Reach("Fish", State::Installed));
    CHECK(game.Count<Part>(hero) == 1);
    REQUIRE(game.Reach("Rain", State::Installed));
    CHECK(game.Count<Part>(hero) == 0);
}

// 게임이 쓸 수 없는 클래스면 켜기가 실패하고 앞 항목의 컴포넌트도 남지 않는다.
TEST(GameFeatureComponents_UnusableEntryFailsTheActivation) {
    GameFeatureLogs logs;
    FeatureGame game("componentsbad");
    // 추상 클래스는 데이터만 보고는 알 수 없다.
    const GameFeatureComponentEntry entries[] = {Entry<HeroActor, Part>(),
                                                 Entry<HeroActor, PawnComponent>()};
    REQUIRE(game.Add("Fish", "", "a") != nullptr && game.AddComponents("Fish", entries));
    REQUIRE(game.Start({.play = true}));
    const ObjectHandle hero = game.Spawn<HeroActor>();
    REQUIRE(game.Go("Fish", State::Active) == ErrorCode::None && game.Frame(4));
    CHECK(game.IsAt("Fish", State::Loaded) && game.Count<Component>(hero) == 0);
    CHECK(game.features->LastError("Fish").Contains("action 1"));
    logs.Pump();
    CHECK(logs.text.Text().Contains(
        "Error: Fish: component entry 1 cannot be used (InvalidArgument)"));
}

// 데이터만 보고 아는 문제다. 첫 문제에서 멈춘다.
TEST(GameFeatureComponents_Validate) {
    using Flags = ComponentRequestFlags;
    GameFeatureComponentEntry noActor = Entry<HeroActor, Part>();
    noActor.actorClass = {};
    GameFeatureComponentEntry noComponent = Entry<HeroActor, Part>();
    noComponent.componentClass = {};
    CHECK(Says({}, ""));
    CHECK(Says({Entry<HeroActor, Part>(), Entry<HeroActor, ExtraPart>()}, ""));
    // 쪽만 다른 같은 항목은 된다.
    CHECK(Says({Entry<HeroActor, Part>(true, false), Entry<HeroActor, Part>(false, true)}, ""));
    CHECK(Says({Entry<HeroActor, Part>(), noActor}, "component entry 1 has no actor class"));
    CHECK(Says({noComponent}, "component entry 0 has no component class"));
    CHECK(Says({Entry<Actor, Part>()},
               "component entry 0 names Actor itself; choose a derived class"));
    CHECK(
        Says({Entry<HeroActor, Part>(false, false)}, "component entry 0 is added on neither side"));
    CHECK(Says({Entry<HeroActor, Part>(), Entry<CartActor, Part>(true, true, Flags::AddUnique),
                Entry<HeroActor, Part>(true, true, Flags::AddUnique)},
               "component entries 0 and 2 name the same classes with different flags"));
}

} // namespace game_feature_components_tests_file
