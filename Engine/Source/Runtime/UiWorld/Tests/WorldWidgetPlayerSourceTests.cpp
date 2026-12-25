#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Engine/Engine.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/PlayerController.generated.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <UiWorld/PlayerScreenUi.h>
#include <UiWorld/WorldWidgetSubsystem.h>

#include "InteractionTools.h"

// 화면에서 광선을 만드는 월드 위젯 포인터의 시험이다(Docs/Design/UiToolkit 53.11.5절 1항): 소유
// Actor로 플레이어를 찾아 그 플레이어의 시점을 쓴다. 엔진과 로컬 플레이어 둘로 본다.

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

namespace rocks::ui {

namespace world_widget_player_source_tests_file {

constexpr double SourceStepSeconds = 1.0 / 60.0;
constexpr Vec2 SourceScreenSize{100, 80};
// 두 번째 플레이어가 보는 자리다(월드 Y).
constexpr double SecondPanelY = 60;

const EngineSubsystemType SourceEngineSubsystems[] = {
    MakeSubsystemType<EngineSubsystem, GameViewportUiSubsystem>("GameViewportUi")};
const LocalPlayerSubsystemType SourcePlayerSubsystems[] = {
    MakeSubsystemType<LocalPlayerSubsystem, PlayerScreenUi>("PlayerScreenUi")};

// 플레이어 둘이 좌우로 나눈 화면에서 저마다 다른 위젯을 정면으로 본다.
struct PlayerSourceBench : InteractionTools {
    PlayerSourceBench() noexcept {
        worldSubsystems[0] = PhysicsWorldSubsystem::Type();
        worldSubsystems[1] = WorldWidgetSubsystem::Type();
        game.localPlayerSubsystems = SourcePlayerSubsystems;
        game.worldSubsystems = Span<const WorldSubsystemType>(worldSubsystems);
        game.defaultMap.name = "PlayerSource";
        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (!madeClient || !madeEngine) {
            return;
        }

        client = Move(madeClient.Value());
        engine = Move(madeEngine.Value());
        config.modules = &test::ProcessModules();
        config.subsystems = SourceEngineSubsystems;
        config.client = client.Get();
        config.fixedFrameDeltaSeconds = SourceStepSeconds;
        if (!engine->Initialize(config)) {
            return;
        }

        auto second = client->WithInstance(
            [](GameInstance& instance) noexcept { return instance.CreateLocalPlayer(1); });
        if (!second) {
            return;
        }

        (void)client->WithInstance([this](GameInstance& instance) noexcept {
            world = instance.CurrentWorld();
            for (uint32 index = 0; index < 2; ++index) {
                (void)instance.WithLocalPlayer(
                    instance.LocalPlayerAt(index), [this, index](LocalPlayer& local) noexcept {
                        controllers[index] = local.PlayerControllerHandle();
                    });
            }
        });
        widgets = world != nullptr ? world->GetSubsystem<WorldWidgetSubsystem>() : nullptr;
        ready = widgets != nullptr && !controllers[0].IsNull() && !controllers[1].IsNull() &&
                MakePanel(0, panels[0]) && MakePanel(SecondPanelY, panels[1]) &&
                widgets->SetPlayerView(0, ViewOf(0)) && widgets->SetPlayerView(1, ViewOf(1));
    }

    ~PlayerSourceBench() noexcept {
        if (engine) {
            CHECK(engine->Shutdown());
        }

        engine.Reset();
        client.Reset();
    }

    // x = 50에서 -X를 보는 시점이다. 한 픽셀이 1 cm이고 화면 가운데가 그 플레이어의 위젯 가운데다.
    static WorldWidgetPlayerView ViewOf(uint32 player) noexcept {
        WorldWidgetPlayerView view;
        view.rectMin = {SourceScreenSize.x * static_cast<float>(player), 0};
        view.rectSize = SourceScreenSize;
        for (double& value : view.viewProjection.m) {
            value = 0;
        }

        // clip.x = (center - y) / 50, clip.y = z / 40, clip.z = x / 100 + 0.5, clip.w = 1
        view.viewProjection.m[4] = -1.0 / 50.0;
        view.viewProjection.m[12] = player == 0 ? 0.0 : SecondPanelY / 50.0;
        view.viewProjection.m[9] = 1.0 / 40.0;
        view.viewProjection.m[2] = 1.0 / 100.0;
        view.viewProjection.m[14] = 0.5;
        view.viewProjection.m[15] = 1.0;
        return view;
    }

    // owner에 source로 광선을 만드는 포인터를 단다.
    ObjectHandle MakeSource(ObjectHandle owner, uint32 user,
                            WidgetInteractionSource source) noexcept {
        const ObjectHandle pointer = Add<WorldWidgetInteractionComponent>(owner);
        const bool made = Edit<WorldWidgetInteractionComponent>(
            pointer, [&](WorldWidgetInteractionComponent& laser) noexcept {
                laser.SetVirtualUser(user, 0);
                laser.SetSource(source);
                return Result<void>::Success();
            });
        return made ? pointer : ObjectHandle{};
    }

    bool Step() noexcept {
        return engine->RunFrame().IsOk();
    }

    SystemAllocator allocator;
    WorldSubsystemType worldSubsystems[2];
    GameInstanceConfig game;
    EngineConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
    WorldWidgetSubsystem* widgets = nullptr;
    ObjectHandle controllers[2];
    Panel panels[2];
    bool ready = false;
};

TEST(UiWorld_InteractionLooksThroughItsOwnPlayersScreen) {
    PlayerSourceBench bench;
    REQUIRE(bench.ready);
    // 컨트롤러에 단 포인터와, 컨트롤러가 조종하는 Pawn에 단 포인터가 저마다 자기 플레이어의
    // 화면 가운데를 본다.
    auto pawn = bench.world->SpawnActor<Pawn>();
    REQUIRE(pawn);
    REQUIRE(bench.Edit<PlayerController>(bench.controllers[1], [&](PlayerController& pc) noexcept {
        return pc.Possess(pawn.Value());
    }));
    const ObjectHandle first =
        bench.MakeSource(bench.controllers[0], 0, WidgetInteractionSource::CenterScreen);
    const ObjectHandle second =
        bench.MakeSource(pawn.Value(), 1, WidgetInteractionSource::CenterScreen);
    REQUIRE(!first.IsNull() && !second.IsNull());
    REQUIRE(bench.Step() && bench.Step());
    CHECK(bench.Hovered(first) == bench.panels[0].component);
    CHECK(bench.Hovered(second) == bench.panels[1].component);
    CHECK(bench.Press(second));
    CHECK(bench.Release(second));
    CHECK(bench.panels[0].clicks == 0 && bench.panels[1].clicks == 1);

    // 그 플레이어의 시점이 없으면 다른 플레이어의 시점을 빌리지 않는다.
    bench.widgets->ClearPlayerView(1);
    REQUIRE(bench.Step());
    CHECK(bench.Hovered(first) == bench.panels[0].component);
    CHECK(bench.Hovered(second).IsNull());
    REQUIRE(bench.widgets->SetPlayerView(1, PlayerSourceBench::ViewOf(1)));
    REQUIRE(bench.Step());
    CHECK(bench.Hovered(second) == bench.panels[1].component);

    // 조종이 끝나면 Pawn의 포인터는 볼 화면이 없다.
    REQUIRE(bench.Edit<PlayerController>(bench.controllers[1], [](PlayerController& pc) noexcept {
        pc.UnPossess();
        return Result<void>::Success();
    }));
    REQUIRE(bench.Step());
    CHECK(bench.Hovered(second).IsNull());
}

TEST(UiWorld_InteractionFollowsItsOwnPlayersMouse) {
    PlayerSourceBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle first =
        bench.MakeSource(bench.controllers[0], 0, WidgetInteractionSource::Mouse);
    const ObjectHandle second =
        bench.MakeSource(bench.controllers[1], 1, WidgetInteractionSource::Mouse);
    REQUIRE(!first.IsNull() && !second.IsNull());
    // 마우스는 두 번째 플레이어의 화면에만 있다.
    WorldWidgetPlayerView view = PlayerSourceBench::ViewOf(1);
    view.pointer = view.rectMin + SourceScreenSize * 0.5f;
    view.hasPointer = true;
    REQUIRE(bench.widgets->SetPlayerView(1, view));
    REQUIRE(bench.Step() && bench.Step());
    CHECK(bench.Hovered(first).IsNull());
    CHECK(bench.Hovered(second) == bench.panels[1].component);

    // 위젯 밖의 픽셀이다.
    view.pointer = view.rectMin + Vec2(2, 2);
    REQUIRE(bench.widgets->SetPlayerView(1, view));
    REQUIRE(bench.Step());
    CHECK(bench.Hovered(second).IsNull());
}

} // namespace world_widget_player_source_tests_file

} // namespace rocks::ui
