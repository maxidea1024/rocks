#include "../../InputActions/Tests/InputAssetScene.h"
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Memory/SystemAllocator.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstance.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <TestSupport/Test.h>
#include <UiScreens/InputIconSet.generated.h>
#include <UiScreens/InputIconSet.h>
#include <UiScreens/Screen.h>
#include <UiScreens/ScreenInputDevice.generated.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <UiWorld/InputIconSettings.generated.h>
#include <UiWorld/InputIconSettings.h>
#include <UiWorld/InputIconSubsystem.h>
#include <UiWorld/PlayerScreenUi.h>

// 입력 아이콘 자료 시험이다(Docs/Design/UiToolkit 51.7절 UG3a). 아이콘 자료 패키지를 쿠킹 장면에
// 만들고 설정 iconSets 경로로 InputIconSubsystem이 요청·상주·조회하는지, 실패·다시 읽기·CVar·장치
// 설정을 본다. 그림 칸에는 아무 대표 에셋(InputAction)이나 잇는다 — 조회는 그 AssetId만 돌려준다.
namespace rocks {

namespace {

using input_asset_test::Id;

// 패키지 id(오름차순으로 만든다 — InputAssetScene 매니페스트 규칙)다.
constexpr uint64 IconImageSpaceLow = 0x10;
constexpr uint64 IconImageSouthLow = 0x11;
constexpr uint64 IconKeyboardSetLow = 0x20;
constexpr uint64 IconPadSetLow = 0x21;
constexpr uint64 IconOtherPadSetLow = 0x22;

const EngineSubsystemType InputIconEngineSubsystems[] = {
    MakeSubsystemType<EngineSubsystem, GameViewportUiSubsystem>("GameViewportUi"),
    MakeSubsystemType<EngineSubsystem, InputIconSubsystem>("InputIcons")};
const LocalPlayerSubsystemType InputIconPlayerSubsystems[] = {
    MakeSubsystemType<LocalPlayerSubsystem, PlayerScreenUi>("PlayerScreenUi")};

// id 패키지의 아이콘 자료를 만들고 key 하나 → 그림 하나를 잇는다.
ObjectHandle InputIconAddSet(input_asset_test::InputAssetScene& scene, uint64 id,
                             ui::ScreenInputDevice device, const char* gamepadName, const char* key,
                             ObjectHandle image) noexcept {
    const ObjectHandle set = scene.AddAsset<ui::InputIconSet>(id);
    ObjectRegistry& source = scene.Source();
    auto borrow = source.Resolve<ui::InputIconSet>(source.OwnerAccess(), set);
    if (set.IsNull() || !borrow) {
        return ObjectHandle{};
    }

    ui::InputIconSet& value = *borrow.Value().Get().Value();
    value.device = device;
    auto index = source.AddElement(source.OwnerAccess(), set, value.keyIcons);
    if (!value.gamepadName.TryAssign(gamepadName) || !index) {
        return ObjectHandle{};
    }

    ui::InputKeyIcon& entry = value.keyIcons[index.Value()];
    entry.icon.imageSize = Vec2{48.0f, 24.0f};
    if (!entry.key.TryAssign(key) ||
        !source
             .SetElementReference(source.OwnerAccess(), set, value.keyIcons, index.Value(),
                                  entry.icon.image, image)
             .IsOk()) {
        return ObjectHandle{};
    }

    return set;
}

// 그림 둘·키보드 자료·"XSX" 패드 자료·"PS5" 패드 자료를 만든다.
bool InputIconBuild(input_asset_test::InputAssetScene& scene) noexcept {
    const ObjectHandle space =
        scene.AddAction(IconImageSpaceLow, Guid{}, input::InputValueType::Boolean);
    const ObjectHandle south =
        scene.AddAction(IconImageSouthLow, Guid{}, input::InputValueType::Boolean);
    return !space.IsNull() && !south.IsNull() &&
           !InputIconAddSet(scene, IconKeyboardSetLow, ui::ScreenInputDevice::KeyboardMouse, "",
                            "SpaceBar", space)
                .IsNull() &&
           !InputIconAddSet(scene, IconPadSetLow, ui::ScreenInputDevice::Gamepad, "XSX",
                            "Gamepad_FaceButton_Bottom", south)
                .IsNull() &&
           !InputIconAddSet(scene, IconOtherPadSetLow, ui::ScreenInputDevice::Gamepad, "PS5",
                            "Gamepad_FaceButton_Bottom", space)
                .IsNull();
}

// 설정 문맥이다(InputIconSettings·CVar 등록, Game 층 text 하나).
struct InputIconSettingsFixture {
    explicit InputIconSettingsFixture(StringView text) noexcept {
        ready = GeneratedType<ui::ScreenInputDevice>::Register(config.types).IsOk() &&
                GeneratedType<InputIconSettings>::Register(config.types).IsOk() &&
                RegisterInputIconSettings(config.Context()).IsOk() &&
                config.Context()
                    .AddLayerText(config::ConfigLayer::Project, "Game.json", "Game", "<test>", text)
                    .IsOk() &&
                config.Context().Sync().IsOk();
    }

    test::config::ConfigFixture config;
    bool ready = false;
};

// 엔진(GameViewportUi·InputIcons, 선택으로 플레이어 client)이다.
struct InputIconEngine {
    explicit InputIconEngine(config::ConfigContext* settings, bool withPlayers = false) noexcept {
        game.localPlayerSubsystems = InputIconPlayerSubsystems;
        game.defaultMap.name = "Hud";
        config.modules = &test::ProcessModules();
        config.subsystems = InputIconEngineSubsystems;
        config.settings = settings;
        config.fixedFrameDeltaSeconds = 1.0 / 60.0;
        players = withPlayers;
    }

    Result<void> Start() noexcept {
        if (players) {
            auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
            if (!madeClient) {
                return Result<void>::Failure(madeClient.Error());
            }

            client = Move(madeClient.Value());
            config.client = client.Get();
        }

        auto made = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        engine = Move(made.Value());
        return engine->Initialize(config);
    }

    ~InputIconEngine() {
        if (engine) {
            CHECK(engine->Shutdown().IsOk());
        }

        engine.Reset();
        // 남은 요청의 callback(엔진 allocator로 만든)은 Cancelled로 다음 Pump에서 놓인다 —
        // allocator보다 먼저 놓도록 한 번 돌린다.
        if (assets != nullptr) {
            CHECK(assets->Pump());
        }

        client.Reset();
    }

    InputIconSubsystem* Icons() const noexcept {
        return engine->GetSubsystem<InputIconSubsystem>();
    }

    // 아이콘 자료를 읽을 AssetManager를 viewport Subsystem에 넣는다.
    void UseAssets(AssetManager& manager) noexcept {
        assets = &manager;
        engine->GetSubsystem<GameViewportUiSubsystem>()->SetInputAssets(&manager);
    }

    // 요청한 자료가 모두 끝날 때까지 Pump한다(로더는 Pump마다 한 단계씩 나아간다).
    bool Settle() noexcept {
        for (uint32 round = 0; round < InputIconPumpLimit; ++round) {
            if (!assets->Pump()) {
                return false;
            }

            if (Icons()->PendingIconSets() == 0) {
                return true;
            }
        }

        return false;
    }

    static constexpr uint32 InputIconPumpLimit = 64;
    SystemAllocator allocator;
    AssetManager* assets = nullptr;
    GameInstanceConfig game;
    EngineConfig config;
    bool players = false;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
};

const input::InputKey InputIconSpace[] = {input::InputKey::FromKey(input::Key::Space)};
const input::InputKey InputIconSouth[] = {
    input::InputKey::FromGamepadButton(input::GamepadButton::South)};
const input::InputKey InputIconF1[] = {input::InputKey::FromKey(input::Key::F1)};

} // namespace

// 설정 경로의 자료를 요청하고(막지 않음 — 준비 전 NotReady), 준비되면 알린 뒤 장치·패드 이름(ASCII
// 대소문자 무시)이 맞는 첫 자료에서 그림 AssetId·크기를 준다. 없는 key는 NotFound다.
TEST(UiWorld_InputIconsLoadSetsFromSettingsAndFindIcons) {
    asset_test::AssetEnv env;
    input_asset_test::InputAssetScene scene(env);
    REQUIRE(scene.Ready() && ui::RegisterScreenTypes(env.modules).IsOk());
    REQUIRE(InputIconBuild(scene) && scene.Start());
    InputIconSettingsFixture settings(
        R"({ "InputIcons": { "iconSets": ["/Game/P32", "/Game/P33", "/Game/P34"] } })");
    REQUIRE(settings.ready);
    {
        InputIconEngine fixture(&settings.config.Context());
        REQUIRE(fixture.Start());
        fixture.UseAssets(*scene.manager);
        InputIconSubsystem* icons = fixture.Icons();
        uint32 changes = 0;
        REQUIRE(icons->OnIconsChanged().TryAddLambda([&changes]() noexcept { ++changes; }));

        CHECK(icons->FindIcon(InputIconSpace, ui::ScreenInputDevice::KeyboardMouse, "").Error() ==
              ErrorCode::NotReady);
        CHECK(icons->PendingIconSets() == 3);
        REQUIRE(fixture.Settle());
        CHECK(icons->PendingIconSets() == 0);
        CHECK(changes >= 3);

        auto space = icons->FindIcon(InputIconSpace, ui::ScreenInputDevice::KeyboardMouse, "");
        REQUIRE(space);
        CHECK(space.Value().image == asset_test::FixedId(IconImageSpaceLow));
        CHECK(space.Value().imageSize.x == 48.0f && space.Value().imageSize.y == 24.0f);

        auto xsx = icons->FindIcon(InputIconSouth, ui::ScreenInputDevice::Gamepad, "xsx");
        REQUIRE(xsx);
        CHECK(xsx.Value().image == asset_test::FixedId(IconImageSouthLow));
        auto ps5 = icons->FindIcon(InputIconSouth, ui::ScreenInputDevice::Gamepad, "PS5");
        REQUIRE(ps5);
        CHECK(ps5.Value().image == asset_test::FixedId(IconImageSpaceLow));
        CHECK(icons->FindIcon(InputIconSouth, ui::ScreenInputDevice::Gamepad, "Switch").Error() ==
              ErrorCode::NotFound);
        CHECK(icons->FindIcon(InputIconSouth, ui::ScreenInputDevice::KeyboardMouse, "").Error() ==
              ErrorCode::NotFound);
        CHECK(icons->FindIcon(InputIconF1, ui::ScreenInputDevice::KeyboardMouse, "").Error() ==
              ErrorCode::NotFound);
        CHECK(icons->FindIcon(InputIconF1, ui::ScreenInputDevice::KeyboardMouse, "").Error() ==
              ErrorCode::NotFound);
        CHECK(
            icons->FindIcon(Span<const input::InputKey>{}, ui::ScreenInputDevice::KeyboardMouse, "")
                .Error() == ErrorCode::InvalidArgument);
    }
}

// 매니페스트에 없는 경로와 InputIconSet이 아닌 에셋은 Error 뒤 기다리지 않는다(NotReady가 아니라
// NotFound). 남은 자료는 그대로 쓴다.
TEST(UiWorld_InputIconsSkipSetsThatFailToLoad) {
    asset_test::AssetEnv env;
    input_asset_test::InputAssetScene scene(env);
    REQUIRE(scene.Ready() && ui::RegisterScreenTypes(env.modules).IsOk());
    REQUIRE(InputIconBuild(scene) && scene.Start());
    InputIconSettingsFixture settings(
        R"({ "InputIcons": { "iconSets": ["/Game/Missing", "/Game/P16", "/Game/P32"] } })");
    REQUIRE(settings.ready);
    {
        InputIconEngine fixture(&settings.config.Context());
        REQUIRE(fixture.Start());
        fixture.UseAssets(*scene.manager);
        InputIconSubsystem* icons = fixture.Icons();
        CHECK(icons->FindIcon(InputIconF1, ui::ScreenInputDevice::KeyboardMouse, "").Error() ==
              ErrorCode::NotReady);
        REQUIRE(fixture.Settle());
        CHECK(icons->PendingIconSets() == 0);
        CHECK(icons->FindIcon(InputIconSpace, ui::ScreenInputDevice::KeyboardMouse, ""));
        CHECK(icons->FindIcon(InputIconF1, ui::ScreenInputDevice::KeyboardMouse, "").Error() ==
              ErrorCode::NotFound);
    }
}

// 설정 문맥이 없는 엔진은 기본값(자료 없음)이라 NotFound다. 시험·도구는 AddIconSet으로 쥔 자료를
// 직접 넣고, InputIconSet이 아닌 lease는 TypeMismatch다.
TEST(UiWorld_InputIconsWithoutSettingsUseAddedSets) {
    asset_test::AssetEnv env;
    input_asset_test::InputAssetScene scene(env);
    REQUIRE(scene.Ready() && ui::RegisterScreenTypes(env.modules).IsOk());
    REQUIRE(InputIconBuild(scene) && scene.Start());
    {
        InputIconEngine fixture(nullptr);
        REQUIRE(fixture.Start());
        InputIconSubsystem* icons = fixture.Icons();
        CHECK(icons->FindIcon(InputIconSpace, ui::ScreenInputDevice::KeyboardMouse, "").Error() ==
              ErrorCode::NotFound);
        auto set = scene.Load(IconKeyboardSetLow);
        auto notSet = scene.Load(IconImageSpaceLow);
        REQUIRE(set && notSet);
        uint32 changes = 0;
        REQUIRE(icons->OnIconsChanged().TryAddLambda([&changes]() noexcept { ++changes; }));
        CHECK(icons->AddIconSet(*scene.manager, Move(notSet.Value())).Error() ==
              ErrorCode::TypeMismatch);
        REQUIRE(icons->AddIconSet(*scene.manager, Move(set.Value())));
        CHECK(changes == 1);
        auto space = icons->FindIcon(InputIconSpace, ui::ScreenInputDevice::KeyboardMouse, "");
        REQUIRE(space);
        CHECK(space.Value().image == asset_test::FixedId(IconImageSpaceLow));
    }
}

// 설정 다시 읽기(InputIcons 절)는 다음 프레임에 목록을 다시 만들고 알린다. `ui.input.show_keys`를
// 끄면 ShowKeys가 거짓이 되고 알린다.
TEST(UiWorld_InputIconsFollowSettingsReloadAndShowKeys) {
    asset_test::AssetEnv env;
    input_asset_test::InputAssetScene scene(env);
    REQUIRE(scene.Ready() && ui::RegisterScreenTypes(env.modules).IsOk());
    REQUIRE(InputIconBuild(scene) && scene.Start());
    InputIconSettingsFixture settings(R"({ "InputIcons": { "iconSets": ["/Game/P32"] } })");
    REQUIRE(settings.ready);
    {
        InputIconEngine fixture(&settings.config.Context());
        REQUIRE(fixture.Start());
        fixture.UseAssets(*scene.manager);
        InputIconSubsystem* icons = fixture.Icons();
        REQUIRE(fixture.engine->RunFrame());
        REQUIRE(fixture.Settle());
        CHECK(icons->FindIcon(InputIconSouth, ui::ScreenInputDevice::Gamepad, "XSX").Error() ==
              ErrorCode::NotFound);
        CHECK(icons->ShowKeys());

        uint32 changes = 0;
        REQUIRE(icons->OnIconsChanged().TryAddLambda([&changes]() noexcept { ++changes; }));
        REQUIRE(settings.config.Context().AddLayerText(
            config::ConfigLayer::Project, "Reload.json", "Game", "<reload>",
            R"({ "InputIcons": { "iconSets": ["/Game/P32", "/Game/P33"] } })"));
        REQUIRE(fixture.engine->RunFrame());
        CHECK(changes == 1);
        CHECK(icons->PendingIconSets() == 2);
        REQUIRE(fixture.Settle());
        CHECK(icons->PendingIconSets() == 0);
        CHECK(icons->FindIcon(InputIconSouth, ui::ScreenInputDevice::Gamepad, "XSX"));

        changes = 0;
        REQUIRE(settings.config.Context().AddAssignment(config::ConfigLayer::Console, "test",
                                                        "ui.input.show_keys", "false"));
        REQUIRE(fixture.engine->RunFrame());
        CHECK(!icons->ShowKeys());
        CHECK(changes == 1);
    }
}

// 플레이어 장치 상태는 설정의 기본 장치·지원 장치·기본 패드 이름으로 시작하고, 패드 종류 바꾸기를
// 막은 설정이면 SetGamepadName이 Unsupported다. 다시 읽기로 지원 장치가 바뀌면 다음 Sync가 넣는다.
TEST(UiWorld_PlayerDeviceStateFollowsInputIconSettings) {
    InputIconSettingsFixture settings(
        R"({ "InputIcons": { "defaultDevice": "Gamepad", "supportsKeyboardMouse": false,
             "defaultGamepadName": "PS5", "canChangeGamepadType": false } })");
    REQUIRE(settings.ready);
    InputIconEngine fixture(&settings.config.Context(), true);
    REQUIRE(fixture.Start());
    const auto withScreens = [&](auto&& fn) noexcept {
        return fixture.client->WithInstance([&](GameInstance& instance) noexcept {
            return instance.WithLocalPlayer(instance.LocalPlayerAt(0),
                                            [&](LocalPlayer& local) noexcept {
                                                return fn(*local.GetSubsystem<PlayerScreenUi>());
                                            });
        });
    };

    REQUIRE(withScreens([](PlayerScreenUi& screens) noexcept {
        SharedPtr<ui::ScreenDeviceState> device = screens.DeviceState();
        CHECK(device->Device() == ui::ScreenInputDevice::Gamepad);
        CHECK(device->GamepadName() == "PS5");
        CHECK(!device->Supports(ui::ScreenInputDevice::KeyboardMouse));
        CHECK(screens.SetGamepadName("XSX").Error() == ErrorCode::Unsupported);
        return Result<void>::Success();
    }));

    REQUIRE(settings.config.Context().AddLayerText(
        config::ConfigLayer::Project, "Reload.json", "Game", "<reload>",
        R"({ "InputIcons": { "supportsKeyboardMouse": true, "canChangeGamepadType": true } })"));
    REQUIRE(fixture.engine->RunFrame());
    REQUIRE(withScreens([](PlayerScreenUi& screens) noexcept {
        screens.Sync(ObjectHandle{}, nullptr);
        SharedPtr<ui::ScreenDeviceState> device = screens.DeviceState();
        CHECK(device->Supports(ui::ScreenInputDevice::KeyboardMouse));
        CHECK(device->GamepadName() == "PS5");
        CHECK(screens.SetGamepadName("XSX"));
        CHECK(device->GamepadName() == "XSX");
        return Result<void>::Success();
    }));
}

} // namespace rocks
