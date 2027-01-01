#include "../../InputActions/Tests/InputAssetScene.h"
#include "FixedTextShaper.h"
#include "IdleViewportHost.h"
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Memory/SystemAllocator.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstance.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/LocalPlayer.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <Input/InputState.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiScreens/Screen.h>
#include <UiScreens/ScreenInputDevice.generated.h>
#include <UiScreens/TouchControlsAsset.generated.h>
#include <UiScreens/TouchControlsAsset.h>
#include <UiScreens/VirtualJoystickElement.h>
#include <UiWorld/GameInputFilter.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <UiWorld/InputIconSettings.generated.h>
#include <UiWorld/InputIconSettings.h>
#include <UiWorld/PlayerScreenUi.h>
#include <UiWorld/PlayerTouchControls.h>

// 화면 터치 조작의 처음부터 끝까지 시험이다(Docs/Design/TouchInput.ko.md 5.3절). 쿠킹 장면의
// TouchControlsAsset을 설정 경로로 읽어 게임 viewport에 띄우고, 손가락 사건을 GameInputFilter에
// 넣어 나온 사건을 InputState로 읽는다.
namespace rocks {

namespace {

// 패키지 id(오름차순)다. 경로는 십진수다("/Game/P48").
constexpr uint64 TouchImageLow = 0x20;
constexpr uint64 TouchDefaultLow = 0x30;
constexpr uint64 TouchOtherLow = 0x31;
constexpr const char* TouchDefaultPath = "/Game/P48";

constexpr Vec2 TouchScreen{1024.0f, 512.0f};
constexpr Vec2 TouchStick{200.0f, 300.0f};
constexpr Vec2 TouchSouth{800.0f, 300.0f};
constexpr Vec2 TouchSpace{500.0f, 300.0f};
constexpr Vec2 TouchEast{200.0f, 300.0f};
constexpr Vec2 TouchNowhere{500.0f, 40.0f};

const EngineSubsystemType TouchEngineSubsystems[] = {
    MakeSubsystemType<EngineSubsystem, GameViewportUiSubsystem>("GameViewportUi")};
const LocalPlayerSubsystemType TouchPlayerSubsystems[] = {
    MakeSubsystemType<LocalPlayerSubsystem, PlayerScreenUi>("PlayerScreenUi"),
    MakeSubsystemType<LocalPlayerSubsystem, PlayerTouchControls>("PlayerTouchControls")};

// 컨트롤 하나를 더한다(배경 100, 엄지 20, 상호작용 200).
bool TouchAddControl(ObjectRegistry& source, ObjectHandle asset, Vec2 center, const char* mainKey,
                     bool button, ObjectHandle image) noexcept {
    return asset_test::WithBorrow<ui::TouchControlsAsset>(
        source, asset, [&](ui::TouchControlsAsset& owner) {
            auto index = source.AddElement(source.OwnerAccess(), asset, owner.controls);
            if (!index) {
                return false;
            }

            ui::TouchControl& control = owner.controls[index.Value()];
            control.center = center;
            control.visualSize = Vec2{100.0f, 100.0f};
            control.thumbSize = Vec2{20.0f, 20.0f};
            control.interactionSize = Vec2{200.0f, 200.0f};
            control.treatAsButton = button;
            return control.mainKey.TryAssign(mainKey).IsOk() &&
                   (image.IsNull() ||
                    source
                        .SetElementReference(source.OwnerAccess(), asset, owner.controls,
                                             index.Value(), control.backgroundImage, image)
                        .IsOk());
        });
}

// 기본 에셋(왼쪽 스틱, South, Space)과 다른 에셋(스틱 자리의 East)이다. 그림에는 아무 대표
// 에셋이나 잇는다(AssetId만 본다).
bool TouchBuild(input_asset_test::InputAssetScene& scene) noexcept {
    ObjectRegistry& source = scene.Source();
    const ObjectHandle image = scene.AddAction(TouchImageLow, input::InputValueType::Boolean);
    const ObjectHandle main = scene.AddAsset<ui::TouchControlsAsset>(TouchDefaultLow);
    const ObjectHandle other = scene.AddAsset<ui::TouchControlsAsset>(TouchOtherLow);
    return !image.IsNull() && !main.IsNull() && !other.IsNull() &&
           TouchAddControl(source, main, TouchStick, "", false, image) &&
           TouchAddControl(source, main, TouchSouth, "Gamepad_FaceButton_Bottom", true, {}) &&
           TouchAddControl(source, main, TouchSpace, "SpaceBar", true, {}) &&
           TouchAddControl(source, other, TouchEast, "Gamepad_FaceButton_Right", true, {});
}

struct TouchBench {
    TouchBench() noexcept : scene(env), viewport(env.allocator, host), toGame(env.allocator) {
        game.localPlayerSubsystems = TouchPlayerSubsystems;
        game.defaultMap.name = "Hud";
        engineConfig.modules = &test::ProcessModules();
        engineConfig.subsystems = TouchEngineSubsystems;
        engineConfig.settings = &settings.Context();
        engineConfig.fixedFrameDeltaSeconds = 1.0 / 60.0;
    }

    // alwaysShow면 터치 화면이 없어도 띄운다. path는 기본 에셋 경로다.
    bool Start(bool alwaysShow, const char* path = TouchDefaultPath) noexcept {
        if (!scene.Ready() || !ui::RegisterScreenTypes(env.modules) || !TouchBuild(scene) ||
            !scene.Start() || !GeneratedType<ui::ScreenInputDevice>::Register(settings.types) ||
            !GeneratedType<InputIconSettings>::Register(settings.types) ||
            !RegisterInputIconSettings(settings.Context()) ||
            !Set("input.always_show_touch_controls", alwaysShow ? "true" : "false") ||
            !Set("input.default_touch_controls", path) || !settings.Context().Sync()) {
            return false;
        }

        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (!madeClient || !madeEngine) {
            return false;
        }

        client = Move(madeClient.Value());
        engine = Move(madeEngine.Value());
        engineConfig.client = client.Get();
        if (!engine->Initialize(engineConfig) || !viewport.Create() ||
            !viewport.Resize(static_cast<uint32>(TouchScreen.x), static_cast<uint32>(TouchScreen.y),
                             1.0f)) {
            return false;
        }

        Subsystem().SetInputAssets(scene.manager.Get());
        if (!Subsystem().Attach(viewport)) {
            return false;
        }

        auto first = client->WithInstance(
            [](GameInstance& instance) noexcept { return instance.LocalPlayerAt(0); });
        if (!first) {
            return false;
        }

        player = first.Value();
        return !player.IsNull() && SetInput(player, &state) && SetMode(InputModeGameAndUi{});
    }

    ~TouchBench() {
        if (engine) {
            Subsystem().Detach();
            CHECK(engine->Shutdown());
        }

        engine.Reset();
        client.Reset();
        if (scene.manager) {
            CHECK(scene.manager->Pump());
        }
    }

    // CVar 값 하나를 넣는다. 켜진 뒤에는 다음 엔진 프레임이 반영한다.
    bool Set(const char* name, const char* value) noexcept {
        return settings.Context()
            .AddAssignment(config::ConfigLayer::Console, "test", name, value)
            .IsOk();
    }

    GameViewportUiSubsystem& Subsystem() noexcept {
        return *engine->GetSubsystem<GameViewportUiSubsystem>();
    }

    bool SetInput(ObjectHandle target, const input::InputState* input) noexcept {
        return client
            ->WithInstance([&](GameInstance& instance) noexcept {
                return instance.SetLocalPlayerInput(target, input);
            })
            .IsOk();
    }

    template <class Mode>
    bool SetMode(const Mode& mode) noexcept {
        return client
            ->WithInstance([&](GameInstance& instance) noexcept {
                return instance.WithLocalPlayer(player, [&](LocalPlayer& local) noexcept {
                    return local.GetSubsystem<PlayerScreenUi>()->SetInputMode(mode);
                });
            })
            .IsOk();
    }

    // 첫 플레이어의 PC가 게임 UI를 숨기거나 보인다(PC를 찾았으면 참).
    bool HideGameUi(bool isHidden) noexcept {
        bool found = false;
        (void)client->WithInstance([&](GameInstance& instance) noexcept {
            ObjectHandle controller;
            (void)instance.WithLocalPlayer(player, [&](LocalPlayer& local) noexcept {
                controller = local.PlayerControllerHandle();
            });
            World* world = instance.CurrentWorld();
            if (world != nullptr && !controller.IsNull()) {
                found = static_cast<bool>(
                    world->With<PlayerController>(controller, [&](PlayerController& pc) noexcept {
                        pc.SetGameUiHidden(isHidden);
                    }));
            }
        });
        return found;
    }

    // 첫 플레이어의 PlayerTouchControls다(플레이어가 있는 동안 유효하다).
    PlayerTouchControls& Controls() noexcept {
        PlayerTouchControls* found = nullptr;
        (void)client->WithInstance([&](GameInstance& instance) noexcept {
            return instance.WithLocalPlayer(player, [&](LocalPlayer& local) noexcept {
                found = local.GetSubsystem<PlayerTouchControls>();
            });
        });
        return *found;
    }

    // 게임 프레임 하나다: 거르기, InputState, 그리기(다음 hit test의 자리).
    bool Frame(std::initializer_list<input::InputEvent> events = {}, bool lost = false) noexcept {
        toGame.Clear();
        if (lost) {
            filter.NoteEventsLost();
        }

        const Span<const input::InputEvent> batch(events.begin(), events.size());
        if (!filter.Filter(*client, viewport, batch, toGame)) {
            return false;
        }

        state.BeginFrame(toGame.View(), lost);
        return Paint();
    }

    bool Paint() noexcept {
        return viewport.App().UpdatePaintCache(ui::Geometry::Root(TouchScreen, {}), 1.0f).IsOk();
    }

    // 요청한 에셋이 끝날 때까지 Pump한 뒤 화면에 반영한다.
    bool Settle() noexcept {
        for (uint32 round = 0; round < PumpLimit; ++round) {
            if (!scene.manager->Pump() || !Frame()) {
                return false;
            }

            if (!Controls().IsLoading()) {
                return Frame();
            }
        }

        return false;
    }

    bool HasControls() noexcept {
        return static_cast<bool>(viewport.TouchControls(player));
    }

    bool South(uint8 pad = 0) const noexcept {
        return state.IsDown(pad, input::GamepadButton::South);
    }

    uint32 CountToGame(input::InputEventType type) const noexcept {
        uint32 count = 0;
        for (const input::InputEvent& event : toGame) {
            count += event.type == type ? 1 : 0;
        }

        return count;
    }

    static constexpr uint32 PumpLimit = 64;
    SystemAllocator allocator;
    asset_test::AssetEnv env;
    input_asset_test::InputAssetScene scene;
    test::config::ConfigFixture settings;
    IdleViewportHost host;
    GameInstanceConfig game;
    EngineConfig engineConfig;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
    GameViewportUi viewport;
    GameInputFilter filter;
    input::InputState state;
    Array<input::InputEvent> toGame;
    ObjectHandle player;
};

input::InputEvent TouchDown(uint8 finger, Vec2 position) noexcept {
    return input::InputEvent::TouchBegan(finger, position.x, position.y);
}

input::InputEvent TouchMove(uint8 finger, Vec2 position) noexcept {
    return input::InputEvent::TouchMoved(finger, position.x, position.y);
}

input::InputEvent TouchUp(uint8 finger, Vec2 position) noexcept {
    return input::InputEvent::TouchEnded(finger, position.x, position.y);
}

} // namespace

// 설정의 에셋을 읽어 띄우고, 스틱·버튼·키보드 버튼의 손가락이 같은 프레임에 게임 입력이 된다. 그
// 손가락은 게임의 터치가 아니다. 컨트롤 밖의 손가락은 게임에 간다.
TEST(UiWorld_TouchControlsReachTheGame) {
    TouchBench bench;
    REQUIRE(bench.Start(true) && bench.Frame());
    CHECK(bench.Controls().IsLoading() && !bench.HasControls());
    REQUIRE(bench.Settle());
    REQUIRE(bench.HasControls());
    CHECK(bench.viewport.TouchControls(bench.player)->State().ControlCount() == 3);
    CHECK(bench.toGame.IsEmpty());

    REQUIRE(bench.Frame({TouchDown(0, TouchStick), TouchDown(1, TouchSouth),
                         TouchDown(2, TouchSpace), TouchDown(3, TouchNowhere)}));
    CHECK(bench.state.IsGamepadConnected(0) && bench.South());
    CHECK(bench.state.WasPressed(0, input::GamepadButton::South));
    CHECK(bench.state.WasPressed(input::Key::Space));
    CHECK(bench.state.TouchCount() == 1 && bench.state.IsTouchDown(3));

    REQUIRE(bench.Frame({TouchMove(0, TouchStick + Vec2{25.0f, 0.0f})}));
    CHECK(math::Abs(bench.state.GamepadAxisRawValue(0, input::GamepadAxis::LeftX) - 0.5f) <
          1.0e-4f);
    // 키는 바뀔 때만 보낸다.
    CHECK(bench.CountToGame(input::InputEventType::KeyDown) == 0);
    REQUIRE(bench.Frame());
    CHECK(math::Abs(bench.state.GamepadAxisRawValue(0, input::GamepadAxis::LeftX) - 0.5f) <
          1.0e-4f);

    REQUIRE(bench.Frame({TouchUp(0, TouchStick), TouchUp(1, TouchSouth), TouchUp(2, TouchSpace)}));
    CHECK(!bench.state.IsGamepadConnected(0));
    CHECK(bench.state.WasReleased(0, input::GamepadButton::South));
    CHECK(bench.state.WasReleased(input::Key::Space));
    CHECK(bench.state.GamepadAxisRawValue(0, input::GamepadAxis::LeftX) == 0.0f);
    REQUIRE(bench.Frame());
    CHECK(bench.toGame.IsEmpty());
}

// 한 프레임 안에 놓았다가 다시 누른 버튼과 키는 놓음과 누름이 함께 간다.
TEST(UiWorld_TouchControlsRepressInOneFrame) {
    TouchBench bench;
    REQUIRE(bench.Start(true) && bench.Settle());
    REQUIRE(bench.Frame({TouchDown(0, TouchSouth), TouchDown(1, TouchSpace)}));
    REQUIRE(bench.Frame({TouchUp(0, TouchSouth), TouchDown(0, TouchSouth), TouchUp(1, TouchSpace),
                         TouchDown(1, TouchSpace)}));
    CHECK(bench.South() && bench.state.WasReleased(0, input::GamepadButton::South));
    CHECK(bench.state.WasPressed(0, input::GamepadButton::South));
    CHECK(bench.state.WasReleased(input::Key::Space) && bench.state.WasPressed(input::Key::Space));
    CHECK(bench.state.IsDown(input::Key::Space));
}

// 보이는 조건: 터치 화면도 설정도 없으면 띄우지 않고 읽지도 않는다. 설정을 켜면 띄우고, 끄면 떼면서
// 놓고 에셋도 놓는다. 마우스를 터치로 쓰는 중이면 띄우고 마우스로 누를 수 있다.
TEST(UiWorld_TouchControlsShowConditions) {
    // 터치 기기에서는 늘 띄우므로 볼 것이 없다.
    if (ROCKS_PLATFORM_ANDROID || ROCKS_PLATFORM_IOS) {
        return;
    }

    TouchBench bench;
    REQUIRE(bench.Start(false) && bench.Settle());
    CHECK(!bench.HasControls() && bench.scene.Leases(TouchDefaultLow) == 0);
    REQUIRE(bench.Set("input.always_show_touch_controls", "true") && bench.engine->RunFrame());
    REQUIRE(bench.Frame() && bench.Settle());
    REQUIRE(bench.HasControls());
    CHECK(bench.scene.LeasesAfterPump(TouchDefaultLow) >= 1);
    REQUIRE(bench.Frame({TouchDown(0, TouchSouth)}));
    CHECK(bench.South());
    REQUIRE(bench.Set("input.always_show_touch_controls", "false") && bench.engine->RunFrame());
    REQUIRE(bench.Frame());
    CHECK(!bench.HasControls() && !bench.South());
    CHECK(bench.scene.LeasesAfterPump(TouchDefaultLow) == 0);

    bench.state.SetMouseTouchEmulation(true);
    REQUIRE(bench.Frame() && bench.Settle());
    REQUIRE(bench.HasControls());
    REQUIRE(bench.Frame({input::InputEvent::MouseMove(TouchSouth.x, TouchSouth.y),
                         input::InputEvent::MouseDown(input::MouseButton::Left)}));
    CHECK(bench.South() && bench.state.TouchCount() == 0);
    REQUIRE(bench.Frame({input::InputEvent::MouseUp(input::MouseButton::Left)}));
    CHECK(!bench.South());
}

// 교체: 새 에셋을 읽는 동안 앞 컨트롤이 그대로 듣고, 준비되면 놓으면서 바뀐다. 빈 id는 끄고
// ActivateDefault는 되돌린다. 읽지 못한 에셋은 앞 컨트롤을 그대로 둔다.
TEST(UiWorld_TouchControlsActivate) {
    TouchBench bench;
    REQUIRE(bench.Start(true) && bench.Settle());
    REQUIRE(bench.Frame({TouchDown(0, TouchSouth)}));
    CHECK(bench.South());
    bench.Controls().Activate(asset_test::FixedId(TouchOtherLow));
    REQUIRE(bench.Frame());
    CHECK(bench.Controls().IsLoading() && bench.South());
    REQUIRE(bench.Settle());
    CHECK(!bench.South());
    CHECK(bench.viewport.TouchControls(bench.player)->State().ControlCount() == 1);
    REQUIRE(bench.Frame({TouchUp(0, TouchSouth), TouchDown(1, TouchEast)}));
    CHECK(bench.state.IsDown(0, input::GamepadButton::East));

    // 형식이 다른 에셋이다.
    bench.Controls().Activate(asset_test::FixedId(TouchImageLow));
    REQUIRE(bench.Settle());
    CHECK(bench.state.IsDown(0, input::GamepadButton::East));

    bench.Controls().Activate(AssetId{});
    REQUIRE(bench.Frame());
    CHECK(!bench.HasControls() && !bench.state.IsDown(0, input::GamepadButton::East));
    CHECK(bench.state.WasReleased(0, input::GamepadButton::East));
    bench.Controls().ActivateDefault();
    REQUIRE(bench.Settle());
    REQUIRE(bench.HasControls());
    CHECK(bench.viewport.TouchControls(bench.player)->State().ControlCount() == 3);
}

// 고르기가 겹칠 때: 읽는 도중에 떠 있는 에셋으로 되돌리면 다시 읽지 않고 잡은 것도 그대로다. 찾지
// 못한 기본 에셋으로 되돌려도 읽던 에셋은 뒤늦게 뜨지 않는다. 에셋 매니저가 없어도 끌 수 있다.
TEST(UiWorld_TouchControlsChangeOfMind) {
    TouchBench bench;
    REQUIRE(bench.Start(true) && bench.Settle());
    REQUIRE(bench.Frame({TouchDown(0, TouchSouth)}));
    bench.Controls().Activate(asset_test::FixedId(TouchOtherLow));
    REQUIRE(bench.Frame());
    CHECK(bench.Controls().IsLoading());
    bench.Controls().ActivateDefault();
    REQUIRE(bench.Frame());
    CHECK(!bench.Controls().IsLoading() && bench.South());
    REQUIRE(bench.Settle());
    CHECK(bench.South());
    CHECK(bench.viewport.TouchControls(bench.player)->State().ControlCount() == 3);

    REQUIRE(bench.Set("input.default_touch_controls", "/Game/NoSuchControls") &&
            bench.engine->RunFrame());
    bench.Controls().Activate(asset_test::FixedId(TouchOtherLow));
    REQUIRE(bench.Frame());
    CHECK(bench.Controls().IsLoading());
    bench.Controls().ActivateDefault();
    REQUIRE(bench.Frame());
    CHECK(!bench.Controls().IsLoading());
    REQUIRE(bench.Settle());
    CHECK(bench.viewport.TouchControls(bench.player)->State().ControlCount() == 3);

    bench.Subsystem().SetInputAssets(nullptr);
    bench.Controls().Activate(asset_test::FixedId(TouchOtherLow));
    REQUIRE(bench.Frame());
    CHECK(bench.HasControls() && bench.South());
    bench.Controls().Activate(AssetId{});
    REQUIRE(bench.Frame());
    CHECK(!bench.HasControls() && !bench.South());
}

// 없는 경로는 띄우지 않고, 경로를 고치면 다시 읽는다. 창을 떼었다 붙이면 새 Element에 다시 넣는다.
TEST(UiWorld_TouchControlsFollowThePathAndTheViewport) {
    TouchBench bench;
    REQUIRE(bench.Start(true, "/Game/NoSuchControls") && bench.Settle());
    CHECK(!bench.HasControls());
    REQUIRE(bench.Set("input.default_touch_controls", TouchDefaultPath) &&
            bench.engine->RunFrame());
    REQUIRE(bench.Frame() && bench.Settle());
    REQUIRE(bench.HasControls());

    bench.Subsystem().Detach();
    CHECK(!bench.HasControls());
    REQUIRE(bench.Frame());
    REQUIRE(bench.Subsystem().Attach(bench.viewport) && bench.Frame());
    REQUIRE(bench.HasControls());
    REQUIRE(bench.Frame({TouchDown(0, TouchSouth)}));
    CHECK(bench.South());
}

// 숨기면 놓고 손가락이 게임에 간다. 메뉴가 게임 입력을 막으면 놓고, 풀리면 아직 잡고 있는 것을 다시
// 보낸다.
TEST(UiWorld_TouchControlsHideAndMenus) {
    TouchBench bench;
    REQUIRE(bench.Start(true) && bench.Settle());
    REQUIRE(bench.Frame({TouchDown(0, TouchSouth)}));
    CHECK(bench.South());
    REQUIRE(bench.SetMode(InputModeUiOnly{}));
    REQUIRE(bench.Frame());
    CHECK(bench.viewport.BlocksGameInput(bench.player) && !bench.South());
    REQUIRE(bench.SetMode(InputModeGameAndUi{}));
    REQUIRE(bench.Frame());
    CHECK(!bench.viewport.BlocksGameInput(bench.player) && bench.South());
    REQUIRE(bench.Frame({TouchUp(0, TouchSouth)}));

    CHECK(bench.Controls().IsVisible());
    REQUIRE(bench.Frame({TouchDown(0, TouchSouth)}));
    bench.Controls().SetVisible(false);
    REQUIRE(bench.Frame());
    CHECK(!bench.Controls().IsVisible() && !bench.South());
    REQUIRE(bench.Frame({TouchUp(0, TouchSouth)}));
    REQUIRE(bench.Frame({TouchDown(0, TouchSouth)}));
    CHECK(!bench.South() && bench.state.TouchCount() == 1);
    REQUIRE(bench.Frame({TouchUp(0, TouchSouth)}));
    bench.Controls().SetVisible(true);
    REQUIRE(bench.Frame());
    REQUIRE(bench.Frame({TouchDown(0, TouchSouth)}));
    CHECK(bench.South());
}

// PC가 게임 UI를 숨기면 터치 조작도 숨어 잡고 있던 것을 놓고, 손가락은 게임에 간다. 고른 보임은
// 바뀌지 않아서 UI를 다시 보이면 돌아오고, 꺼 둔 조작은 꺼진 채로 있는다.
TEST(UiWorld_TouchControlsHideWithTheGameUi) {
    TouchBench bench;
    REQUIRE(bench.Start(true) && bench.Settle());
    REQUIRE(bench.Frame({TouchDown(0, TouchSouth)}));
    CHECK(bench.South() && !bench.viewport.IsPlayerUiHidden(bench.player));

    REQUIRE(bench.HideGameUi(true));
    REQUIRE(bench.Frame());
    CHECK(bench.viewport.IsPlayerUiHidden(bench.player) && bench.HasControls());
    CHECK(!bench.viewport.TouchControls(bench.player)->IsShown() && !bench.South());
    CHECK(bench.Controls().IsVisible());
    REQUIRE(bench.Frame({TouchUp(0, TouchSouth)}));
    REQUIRE(bench.Frame({TouchDown(0, TouchSouth)}));
    CHECK(!bench.South() && bench.state.TouchCount() == 1);
    REQUIRE(bench.Frame({TouchUp(0, TouchSouth)}));

    REQUIRE(bench.HideGameUi(false));
    REQUIRE(bench.Frame());
    CHECK(bench.viewport.TouchControls(bench.player)->IsShown());
    REQUIRE(bench.Frame({TouchDown(0, TouchSouth)}));
    CHECK(bench.South());
    REQUIRE(bench.Frame({TouchUp(0, TouchSouth)}));

    bench.Controls().SetVisible(false);
    REQUIRE(bench.HideGameUi(true));
    REQUIRE(bench.Frame());
    REQUIRE(bench.HideGameUi(false));
    REQUIRE(bench.Frame());
    CHECK(!bench.viewport.TouchControls(bench.player)->IsShown());
    CHECK(!bench.viewport.IsPlayerUiHidden(ObjectHandle{}));
}

// 게임 viewport가 마우스를 capture한 동안에도 손가락은 화면 UI를 먼저 거치고, 마우스는 게임에
// 간다(TD29).
TEST(UiWorld_TouchControlsWorkWhileTheMouseIsCaptured) {
    TouchBench bench;
    REQUIRE(bench.Start(true) && bench.Settle());
    REQUIRE(bench.SetMode(InputModeGameOnly{}));
    REQUIRE(bench.viewport.IsCaptured());
    REQUIRE(bench.Frame({TouchDown(0, TouchSouth), TouchDown(1, TouchNowhere)}));
    CHECK(bench.South() && bench.state.TouchCount() == 1 && bench.viewport.IsCaptured());
    REQUIRE(bench.Frame({TouchUp(0, TouchSouth), TouchUp(1, TouchNowhere),
                         input::InputEvent::MouseDown(input::MouseButton::Left)}));
    CHECK(!bench.South() && bench.state.IsDown(input::MouseButton::Left));
}

// 실제 키보드와 화면 단추가 같은 키를 누르면 둘 다 놓을 때까지 눌림이다. 어느 쪽이 먼저 놓아도
// 같다.
TEST(UiWorld_TouchControlsShareKeysWithTheKeyboard) {
    using input::InputEvent;
    using input::Key;
    TouchBench bench;
    REQUIRE(bench.Start(true) && bench.Settle());
    REQUIRE(bench.Frame({InputEvent::KeyDown(Key::Space)}));
    REQUIRE(bench.Frame({TouchDown(0, TouchSpace)}));
    CHECK(bench.state.IsDown(Key::Space) && !bench.state.WasPressed(Key::Space));
    REQUIRE(bench.Frame({InputEvent::KeyUp(Key::Space)}));
    CHECK(bench.state.IsDown(Key::Space) && !bench.state.WasReleased(Key::Space));
    REQUIRE(bench.Frame({TouchUp(0, TouchSpace)}));
    CHECK(!bench.state.IsDown(Key::Space) && bench.state.WasReleased(Key::Space));

    REQUIRE(bench.Frame({TouchDown(0, TouchSpace)}));
    REQUIRE(bench.Frame({InputEvent::KeyDown(Key::Space)}));
    REQUIRE(bench.Frame({TouchUp(0, TouchSpace)}));
    CHECK(bench.state.IsDown(Key::Space));
    REQUIRE(bench.Frame({InputEvent::KeyUp(Key::Space)}));
    CHECK(!bench.state.IsDown(Key::Space));
}

// 둘이 같은 키를 누른 채 덮는 입력 층을 열면 게임에는 놓음이 한 번만 간다. 그 뒤 손가락과 키를
// 떼어도 더 가지 않는다.
TEST(UiWorld_TouchControlsReleaseSharedKeysOnceForOverlayInput) {
    using input::InputEvent;
    using input::Key;
    TouchBench bench;
    REQUIRE(bench.Start(true) && bench.Settle());
    auto shaper = SharedPtr<ui::FixedTextShaper>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(shaper);
    auto made = SharedPtr<ui::EditableText>::TryMake(bench.allocator, bench.allocator,
                                                     shaper.Value(), ui::Platform{}, false);
    REQUIRE(made && made.Value()->Initialize("", 12.0f));
    const SharedPtr<ui::EditableText> layer = made.Value();
    ui::CanvasSlot slot;
    slot.alignment = {};
    slot.offset = Vec4(0.0f, 0.0f, TouchScreen.x, TouchScreen.y);
    REQUIRE(bench.viewport.OverlayLayer()->TryAddSlot(layer, slot));
    layer->SetVisibility(ui::Visibility::Collapsed);
    REQUIRE(bench.Paint());

    REQUIRE(bench.Frame({InputEvent::KeyDown(Key::Space), TouchDown(0, TouchSpace)}));
    REQUIRE(bench.Frame());
    REQUIRE(bench.state.IsDown(Key::Space));
    layer->SetVisibility(ui::Visibility::Visible);
    REQUIRE(bench.Paint());
    REQUIRE(bench.viewport.BeginOverlayInput(layer, layer));
    REQUIRE(bench.Frame());
    CHECK(bench.CountToGame(input::InputEventType::KeyUp) == 1);
    CHECK(!bench.state.IsDown(Key::Space));
    REQUIRE(bench.Frame({InputEvent::KeyUp(Key::Space), TouchUp(0, TouchSpace)}));
    CHECK(bench.CountToGame(input::InputEventType::KeyUp) == 0);

    bench.viewport.EndOverlayInput();
    REQUIRE(bench.viewport.OverlayLayer()->RemoveChild(*layer));
    REQUIRE(bench.Frame());
    CHECK(bench.CountToGame(input::InputEventType::KeyUp) == 0);
}

// 유실과 focus 상실은 잡고 있던 것을 놓는다. 손가락을 떼었다 다시 누르면 다시 잡힌다.
TEST(UiWorld_TouchControlsReleaseOnLoss) {
    TouchBench bench;
    REQUIRE(bench.Start(true) && bench.Settle());
    REQUIRE(bench.Frame({TouchDown(0, TouchSouth), TouchDown(1, TouchSpace)}));
    // 버려진 사건이 손을 뗀 것이었다.
    REQUIRE(bench.Frame({}, true));
    CHECK(!bench.South() && !bench.state.IsDown(input::Key::Space));
    REQUIRE(bench.Frame());
    CHECK(!bench.South() && !bench.state.IsDown(input::Key::Space));
    REQUIRE(bench.Frame({TouchDown(0, TouchSouth), TouchDown(1, TouchSpace)}));
    CHECK(bench.state.WasPressed(0, input::GamepadButton::South));
    CHECK(bench.state.WasPressed(input::Key::Space));

    REQUIRE(bench.Frame({input::InputEvent::FocusLost()}));
    CHECK(!bench.South() && !bench.state.IsDown(input::Key::Space));
    REQUIRE(bench.Frame());
    CHECK(!bench.South());
    // 같은 묶음에서 focus를 잃고 다시 누른 것은 새 누름이다.
    REQUIRE(bench.Frame({TouchDown(0, TouchSouth)}));
    REQUIRE(bench.Frame({input::InputEvent::FocusLost(), TouchDown(0, TouchSouth)}));
    CHECK(bench.South() && bench.state.WasReleased(0, input::GamepadButton::South));

    // 입력을 갈아 끼우면 놓는다.
    bench.filter.Reset();
    REQUIRE(bench.Frame());
    CHECK(!bench.South());
}

// 유실 뒤의 누름은 옛 주인을 따르지 않는다: 조작을 잡던 손가락이 빈 곳에 닿으면 게임에, 게임을
// 잡던 손가락이 조작에 닿으면 조작에만 간다. 게임이 누르던 키를 화면 단추로 누를 수 있다.
TEST(UiWorld_TouchControlsForgetOwnersOnLoss) {
    TouchBench bench;
    REQUIRE(bench.Start(true) && bench.Settle());
    REQUIRE(bench.Frame({TouchDown(0, TouchSouth), TouchDown(1, TouchNowhere),
                         input::InputEvent::KeyDown(input::Key::Space)}));
    CHECK(bench.South() && bench.state.IsTouchDown(1) && bench.state.IsDown(input::Key::Space));
    REQUIRE(bench.Frame({}, true));
    REQUIRE(bench.Frame(
        {TouchDown(0, TouchNowhere), TouchDown(1, TouchSouth), TouchDown(2, TouchSpace)}));
    CHECK(bench.state.IsTouchDown(0) && !bench.state.IsTouchDown(1) && bench.South());
    CHECK(bench.state.WasPressed(input::Key::Space));

    // 유실 프레임에 남은 사건의 누름도 끝을 잃었을 수 있다.
    REQUIRE(
        bench.Frame({TouchUp(0, TouchNowhere), TouchUp(1, TouchSouth), TouchUp(2, TouchSpace)}));
    REQUIRE(bench.Frame({TouchDown(0, TouchSouth)}, true));
    CHECK(!bench.South());
    REQUIRE(bench.Frame({TouchDown(0, TouchNowhere)}));
    CHECK(!bench.South() && bench.state.IsTouchDown(0));
}

// 거르기가 실패한 프레임 뒤에는 잡고 있던 것을 놓고, 그 다음 프레임에 새로 닿은 손가락은 잡는다.
TEST(UiWorld_TouchControlsRecoverFromAFailedFrame) {
    TouchBench bench;
    REQUIRE(bench.Start(true) && bench.Settle());
    REQUIRE(bench.Frame({TouchDown(0, TouchSouth)}));
    CHECK(bench.South());
    test::NFailAllocator failing(bench.allocator);
    Array<input::InputEvent> toGame(failing);
    failing.FailOnAttempt(1);
    auto failed = bench.filter.Filter(*bench.client, bench.viewport, {}, toGame);
    failing.DisableFailure();
    REQUIRE(!failed && failed.Error() == ErrorCode::OutOfMemory);
    CHECK(toGame.IsEmpty());
    bench.state.BeginFrame({}, true);
    CHECK(!bench.South());
    REQUIRE(bench.Frame({TouchDown(1, TouchSpace)}));
    CHECK(!bench.South() && bench.state.IsDown(input::Key::Space));
    REQUIRE(bench.Frame());
    CHECK(!bench.South() && bench.state.IsDown(input::Key::Space));
}

// 한 프레임 안에 눌렀다 뗀 버튼도 게임에 눌림 한 번으로 간다(TD27).
TEST(UiWorld_TouchControlsOneFrameTap) {
    TouchBench bench;
    REQUIRE(bench.Start(true) && bench.Settle());
    REQUIRE(bench.Frame({TouchDown(0, TouchSouth), TouchUp(0, TouchSouth)}));
    CHECK(bench.South() && bench.state.WasPressed(0, input::GamepadButton::South));
    REQUIRE(bench.Frame());
    CHECK(!bench.South() && bench.state.WasReleased(0, input::GamepadButton::South));
}

// 손가락을 받는 첫 플레이어에게만 뜬다(TD32). 값은 그 플레이어의 ControllerId 패드로 간다.
// 플레이어를 지워도 다음 프레임이 놓음을 보낸다.
TEST(UiWorld_TouchControlsRemovedPlayerReleases) {
    TouchBench bench;
    REQUIRE(bench.Start(true) && bench.Settle());
    auto second = bench.client->WithInstance(
        [](GameInstance& instance) noexcept { return instance.CreateLocalPlayer(1); });
    REQUIRE(second && bench.SetInput(second.Value(), &bench.state));
    REQUIRE(bench.Settle() && bench.Frame());
    CHECK(bench.HasControls() && !bench.viewport.TouchControls(second.Value()));
    // 손가락은 첫 플레이어의 것이라, 첫 플레이어를 지우면 둘째가 첫 플레이어가 된다.
    REQUIRE(bench.Frame({TouchDown(0, TouchSouth)}));
    CHECK(bench.South(0) && !bench.South(1));
    const ObjectHandle first = bench.player;
    REQUIRE(bench.client->WithInstance(
        [first](GameInstance& instance) noexcept { return instance.RemoveLocalPlayer(first); }));
    bench.player = second.Value();
    REQUIRE(bench.Settle());
    CHECK(!bench.South(0));
    REQUIRE(bench.HasControls());
    REQUIRE(bench.Frame({TouchUp(0, TouchSouth)}));
    REQUIRE(bench.Frame({TouchDown(0, TouchSouth)}));
    CHECK(!bench.South(0) && bench.South(1));
}

} // namespace rocks
