#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Engine/Engine.h>
#include <Gameplay/Components/HapticComponent.generated.h>
#include <Gameplay/Components/HapticComponent.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/PlayerController.generated.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// 플레이어가 느끼는 월드의 진동 시험이다(Docs/Design/InputActions 10.5절, IA12b).
using namespace rocks;
namespace player_controller_haptic_tests_file {

namespace {

constexpr double NearX = 0.0;
constexpr double FarX = 600.0;
constexpr float Level = 0.8f;

struct Fixture {
    Fixture() noexcept {
        game.timeStep = {1.0 / 60.0, 0.25, 8};
        game.defaultMap.name = "Arena";
        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = 1.0 / 60.0;
    }

    ~Fixture() {
        if (engine) {
            CHECK(engine->Shutdown().IsOk());
        }

        engine.Reset();
        client.Reset();
    }

    bool Start() noexcept {
        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (!madeClient || !madeEngine) {
            return false;
        }

        client = Move(madeClient.Value());
        config.client = client.Get();
        engine = Move(madeEngine.Value());
        if (!engine->Initialize(config)) {
            return false;
        }

        (void)client->WithInstance([this](GameInstance& instance) noexcept {
            world = instance.CurrentWorld();
            CHECK(instance.CreateLocalPlayer(1));
            for (uint32 index = 0; index < 2; ++index) {
                (void)instance.WithLocalPlayer(
                    instance.LocalPlayerAt(index), [this, index](LocalPlayer& local) noexcept {
                        controllers[index] = local.PlayerControllerHandle();
                    });
            }
        });
        return world != nullptr && !controllers[0].IsNull() && !controllers[1].IsNull();
    }

    // x에 Pawn을 만들어 조종하게 한다.
    bool PlacePlayer(ObjectHandle controller, double x) noexcept {
        const auto pawn = world->SpawnActor<Pawn>();
        const auto root = pawn ? world->AddComponent<SceneComponent>(pawn.Value())
                               : Result<ObjectHandle>::Failure(pawn.Error());
        if (!root) {
            return false;
        }

        bool placed = false;
        (void)world->With<SceneComponent>(root.Value(), [&](SceneComponent& scene) noexcept {
            placed = scene.SetRelativeLocation(Vec3d(x, 0.0, 0.0)).IsOk();
        });
        (void)world->With<Actor>(pawn.Value(), [&](Actor& actor) noexcept {
            placed = placed && actor.SetRootComponent(root.Value()).IsOk();
        });
        (void)world->With<PlayerController>(controller, [&](PlayerController& value) noexcept {
            placed = placed && value.Possess(pawn.Value()).IsOk();
        });
        return placed;
    }

    // NearX에서 계속 떠는 진동이다.
    bool AddHaptic() noexcept {
        const auto actor = world->SpawnActor<Actor>();
        const auto component = actor ? world->AddComponent<HapticComponent>(actor.Value())
                                     : Result<ObjectHandle>::Failure(actor.Error());
        if (!component) {
            return false;
        }

        input::HapticEffect effect(allocator);
        effect.id = Guid{0x504348, 1};
        input::HapticChannel channel(allocator);
        ShapeAttenuationSettings attenuation(allocator);
        attenuation.shapeExtents = Vec3(100.0f, 0.0f, 0.0f);
        attenuation.falloffDistance = 1000.0f;
        bool played = channel.curve.TryAddKey(0.0f, Level) &&
                      channel.curve.TryAddKey(1000.0f, Level) &&
                      effect.channels.TryPushBack(Move(channel));
        (void)world->With<HapticComponent>(
            component.Value(), [&](HapticComponent& haptic) noexcept {
                played = played && haptic.SetEffect(effect) &&
                         haptic.AdjustAttenuation(attenuation) && haptic.Play();
            });
        return played;
    }

    float Motor(uint32 player) noexcept {
        float motor = -1.0f;
        (void)world->With<PlayerController>(
            controllers[player],
            [&](PlayerController& value) noexcept { motor = value.MotorOutput().leftLarge; });
        return motor;
    }

    SystemAllocator allocator;
    GameInstanceConfig game;
    EngineConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
    World* world = nullptr;
    ObjectHandle controllers[2];
};

bool Near(float actual, float expected) noexcept {
    return math::Abs(actual - expected) <= 1.0e-4f;
}

} // namespace

// 플레이어마다 자기 Pawn의 자리에서 느낀다. 일시정지 중에는 0이고, 설정의 배율과 끔을 따른다.
TEST(PlayerControllerHaptic_EachPlayerFeelsTheirDistance) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.PlacePlayer(fixture.controllers[0], NearX));
    REQUIRE(fixture.PlacePlayer(fixture.controllers[1], FarX));
    REQUIRE(fixture.AddHaptic());
    REQUIRE(fixture.engine->RunFrame());
    CHECK(Near(fixture.Motor(0), Level));
    CHECK(Near(fixture.Motor(1), Level * 0.5f));

    fixture.world->SetPaused(true);
    REQUIRE(fixture.engine->RunFrame());
    CHECK(fixture.Motor(0) == 0.0f && fixture.Motor(1) == 0.0f);
    fixture.world->SetPaused(false);

    REQUIRE(fixture.world->With<PlayerController>(
        fixture.controllers[0],
        [](PlayerController& value) noexcept { value.ApplyHapticSettings(0.5f, true); }));
    REQUIRE(fixture.world->With<PlayerController>(
        fixture.controllers[1],
        [](PlayerController& value) noexcept { value.ApplyHapticSettings(1.0f, false); }));
    REQUIRE(fixture.engine->RunFrame());
    CHECK(Near(fixture.Motor(0), Level * 0.5f));
    CHECK(fixture.Motor(1) == 0.0f);
}

// Pawn을 놓은 플레이어는 그 자리에서 느낀다.
TEST(PlayerControllerHaptic_KeepsPlaceWithoutPawn) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.PlacePlayer(fixture.controllers[0], FarX));
    REQUIRE(fixture.AddHaptic());
    REQUIRE(fixture.world->With<PlayerController>(fixture.controllers[0],
                                                  [](PlayerController& value) noexcept {
                                                      value.UnPossess();
                                                      CHECK(value.PawnHandle().IsNull());
                                                  }));
    REQUIRE(fixture.engine->RunFrame());
    CHECK(Near(fixture.Motor(0), Level * 0.5f));
    REQUIRE(fixture.world->With<PlayerController>(
        fixture.controllers[0], [](PlayerController& value) noexcept {
            CHECK(value.SetStreamingOrigin(Vec3d(NearX, 0.0, 0.0)));
        }));
    REQUIRE(fixture.engine->RunFrame());
    CHECK(Near(fixture.Motor(0), Level));
}

} // namespace player_controller_haptic_tests_file
