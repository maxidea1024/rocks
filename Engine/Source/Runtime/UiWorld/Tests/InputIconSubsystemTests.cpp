#include "../../InputActions/Tests/InputAssetScene.h"
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/ScopeExit.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstance.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <Input/InputState.h>
#include <TestSupport/Test.h>
#include <UiFramework/Controls/Image.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWorld/ActionIconWidget.generated.h>
#include <UiWorld/ActionIconWidget.h>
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
    InputIconSubsystemType()};

// 종료 순서 시험의 관찰자다. InputIcons 뒤에 만들어져 먼저 정리되며(EngineAssets 자리), 그때
// 아이콘 자료의 lease 수와 조회 결과를 적는다 — 엔진이 부른 BeginShutdown이 이미 놓았어야 한다.
input_asset_test::InputAssetScene* InputIconProbeScene = nullptr;
uint32 InputIconProbeLeases = NumericLimits<uint32>::Max();
ErrorCode InputIconProbeFind = ErrorCode::None;

class InputIconShutdownProbe final : public EngineSubsystem {
public:
    void Deinitialize(Engine& engine) noexcept override {
        if (InputIconProbeScene != nullptr) {
            InputIconProbeLeases = InputIconProbeScene->LeasesAfterPump(IconKeyboardSetLow);
        }

        const input::InputKey space[] = {input::InputKey::FromKey(input::Key::Space)};
        if (auto* icons = engine.GetSubsystem<InputIconSubsystem>()) {
            auto found = icons->FindIcon(space, ui::ScreenInputDevice::KeyboardMouse, "");
            InputIconProbeFind = found ? ErrorCode::None : found.Error();
        }
    }
};

const SubsystemKey InputIconProbeOrder[] = {SubsystemKeyOf<InputIconSubsystem>()};
// 목록 순서를 일부러 뒤집는다(선택 의존이 만들기 순서를 정한다).
const EngineSubsystemType InputIconReversedSubsystems[] = {
    MakeSubsystemType<EngineSubsystem, InputIconShutdownProbe>("InputIconProbe", {},
                                                               InputIconProbeOrder),
    InputIconSubsystemType(),
    MakeSubsystemType<EngineSubsystem, GameViewportUiSubsystem>("GameViewportUi")};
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

// 설정 문맥이다(InputIconSettings·CVar 등록, Game 층 text 하나). registerIcons가 거짓이면 UiWorld
// RegisterSettings를 거치지 않은 문맥이다.
struct InputIconSettingsFixture {
    explicit InputIconSettingsFixture(StringView text, bool registerIcons = true) noexcept {
        ready = GeneratedType<ui::ScreenInputDevice>::Register(config.types).IsOk() &&
                GeneratedType<InputIconSettings>::Register(config.types).IsOk() &&
                (!registerIcons || RegisterInputIconSettings(config.Context()).IsOk()) &&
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
        auto extra = scene.Load(IconOtherPadSetLow);
        REQUIRE(extra);
        REQUIRE(icons->AddIconSet(*scene.manager, Move(extra.Value())));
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
        // 새 자료가 준비되는 동안 옛 목록이 답한다(접히지 않는다). 옛 목록에 없는 것은 새 목록을
        // 기다린다.
        CHECK(icons->FindIcon(InputIconSpace, ui::ScreenInputDevice::KeyboardMouse, ""));
        CHECK(icons->FindIcon(InputIconSouth, ui::ScreenInputDevice::Gamepad, "XSX").Error() ==
              ErrorCode::NotReady);
        // AddIconSet 자료도 다시 읽는 동안 답한다(3abe2574c 리뷰 시험 F).
        CHECK(icons->FindIcon(InputIconSouth, ui::ScreenInputDevice::Gamepad, "PS5"));
        // 앞 다시 읽기가 끝나기 전에 온 다시 읽기도 답하던 옛 자료를 놓지 않는다.
        REQUIRE(settings.config.Context().AddLayerText(
            config::ConfigLayer::Project, "Reload2.json", "Game", "<reload2>",
            R"({ "InputIcons": { "iconSets": ["/Game/P32", "/Game/P33", "/Game/P34"] } })"));
        REQUIRE(fixture.engine->RunFrame());
        CHECK(icons->PendingIconSets() == 3);
        CHECK(icons->FindIcon(InputIconSpace, ui::ScreenInputDevice::KeyboardMouse, ""));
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

// 설정 순서가 앞인 자료가 아직 준비되지 않았으면 뒤 자료(AddIconSet)가 맞아도 NotReady다 — 앞
// 자료가 준비되면 그 답이 이긴다(UE 동기 로드와 같은 결과).
TEST(UiWorld_InputIconsEarlierPendingSetBlocksLaterAnswers) {
    asset_test::AssetEnv env;
    input_asset_test::InputAssetScene scene(env);
    REQUIRE(scene.Ready() && ui::RegisterScreenTypes(env.modules).IsOk());
    REQUIRE(InputIconBuild(scene) && scene.Start());
    InputIconSettingsFixture settings(R"({ "InputIcons": { "iconSets": ["/Game/P34"] } })");
    REQUIRE(settings.ready);
    {
        InputIconEngine fixture(&settings.config.Context());
        REQUIRE(fixture.Start());
        fixture.UseAssets(*scene.manager);
        InputIconSubsystem* icons = fixture.Icons();
        auto later = scene.Load(IconPadSetLow);
        REQUIRE(later);
        REQUIRE(icons->AddIconSet(*scene.manager, Move(later.Value())));
        CHECK(icons->PendingIconSets() == 1);
        CHECK(icons->FindIcon(InputIconSouth, ui::ScreenInputDevice::Gamepad, "XSX").Error() ==
              ErrorCode::NotReady);

        REQUIRE(fixture.Settle());
        auto xsx = icons->FindIcon(InputIconSouth, ui::ScreenInputDevice::Gamepad, "XSX");
        REQUIRE(xsx);
        CHECK(xsx.Value().image == asset_test::FixedId(IconImageSouthLow));
    }
}

// 시작할 때 AssetManager가 없으면 Warning 뒤 NotFound이고, 호스트가 나중에 매니저를 정하면 다음
// 프레임에 읽는다.
TEST(UiWorld_InputIconsLoadWhenAssetManagerAppearsLater) {
    asset_test::AssetEnv env;
    input_asset_test::InputAssetScene scene(env);
    REQUIRE(scene.Ready() && ui::RegisterScreenTypes(env.modules).IsOk());
    REQUIRE(InputIconBuild(scene) && scene.Start());
    InputIconSettingsFixture settings(R"({ "InputIcons": { "iconSets": ["/Game/P32"] } })");
    REQUIRE(settings.ready);
    {
        InputIconEngine fixture(&settings.config.Context());
        REQUIRE(fixture.Start());
        InputIconSubsystem* icons = fixture.Icons();
        REQUIRE(fixture.engine->RunFrame());
        CHECK(icons->FindIcon(InputIconSpace, ui::ScreenInputDevice::KeyboardMouse, "").Error() ==
              ErrorCode::NotFound);

        fixture.UseAssets(*scene.manager);
        REQUIRE(fixture.engine->RunFrame());
        CHECK(icons->PendingIconSets() == 1);
        REQUIRE(fixture.Settle());
        CHECK(icons->FindIcon(InputIconSpace, ui::ScreenInputDevice::KeyboardMouse, ""));
    }
}

// lease는 BeginShutdown에서 놓는다 — 목록 순서를 뒤집어도 InputIcons 뒤에 만들어져 먼저 정리되는
// Subsystem(EngineAssets 자리)이 정리될 때 이미 lease가 없다. 그 뒤 조회는 ShuttingDown이다.
TEST(UiWorld_InputIconsReleaseLeasesAtBeginShutdown) {
    asset_test::AssetEnv env;
    input_asset_test::InputAssetScene scene(env);
    REQUIRE(scene.Ready() && ui::RegisterScreenTypes(env.modules).IsOk());
    REQUIRE(InputIconBuild(scene) && scene.Start());
    InputIconSettingsFixture settings(R"({ "InputIcons": { "iconSets": ["/Game/P32"] } })");
    REQUIRE(settings.ready);
    InputIconProbeScene = &scene;
    InputIconProbeLeases = NumericLimits<uint32>::Max();
    InputIconProbeFind = ErrorCode::None;
    ROCKS_ON_SCOPE_EXIT {
        InputIconProbeScene = nullptr;
    };
    {
        InputIconEngine fixture(&settings.config.Context());
        fixture.config.subsystems = InputIconReversedSubsystems;
        REQUIRE(fixture.Start());
        fixture.UseAssets(*scene.manager);
        REQUIRE(fixture.engine->RunFrame());
        REQUIRE(fixture.Settle());
        CHECK(fixture.Icons()->FindIcon(InputIconSpace, ui::ScreenInputDevice::KeyboardMouse, ""));
        CHECK(scene.LeasesAfterPump(IconKeyboardSetLow) == 1);

        REQUIRE(fixture.engine->Shutdown());
        fixture.engine.Reset();
        CHECK(InputIconProbeLeases == 0);
        CHECK(InputIconProbeFind == ErrorCode::ShuttingDown);
    }
}

// UiWorld RegisterSettings를 거치지 않은 설정 문맥이어도 죽지 않는다 — 아이콘은 기본값(자료
// 없음)이고 플레이어 장치 상태는 KeyboardMouse·Generic으로 시작한다(각각 Warning 한 번).
TEST(UiWorld_InputIconsUnregisteredSettingsUseDefaults) {
    InputIconSettingsFixture settings("{}", false);
    REQUIRE(settings.ready);
    InputIconEngine fixture(&settings.config.Context(), true);
    REQUIRE(fixture.Start());
    REQUIRE(fixture.engine->RunFrame());
    InputIconSubsystem* icons = fixture.Icons();
    CHECK(icons->ShowKeys());
    CHECK(icons->FindIcon(InputIconSpace, ui::ScreenInputDevice::KeyboardMouse, "").Error() ==
          ErrorCode::NotFound);
    REQUIRE(fixture.client->WithInstance([](GameInstance& instance) noexcept {
        return instance.WithLocalPlayer(instance.LocalPlayerAt(0), [](LocalPlayer& local) noexcept {
            SharedPtr<ui::ScreenDeviceState> device =
                local.GetSubsystem<PlayerScreenUi>()->DeviceState();
            CHECK(device->Device() == ui::ScreenInputDevice::KeyboardMouse);
            CHECK(device->GamepadName() == InputIconSettings::GenericGamepad);
            return Result<void>::Success();
        });
    }));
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

namespace {

constexpr Guid ActionIconContextId{0x55473351, 0x10};

// 첫 플레이어의 PlayerScreenUi와 PC로 fn(PlayerScreenUi&, ObjectHandle pcHandle,
// PlayerController&)을 부른다(PC를 풀었으면 참).
template <class Fn>
bool ActionIconWithPlayer(InputIconEngine& fixture, Fn&& fn) noexcept {
    bool called = false;
    (void)fixture.client->WithInstance([&](GameInstance& instance) noexcept {
        PlayerScreenUi* screens = nullptr;
        ObjectHandle controller;
        (void)instance.WithLocalPlayer(instance.LocalPlayerAt(0), [&](LocalPlayer& local) noexcept {
            screens = local.GetSubsystem<PlayerScreenUi>();
            controller = local.PlayerControllerHandle();
        });
        World* world = instance.CurrentWorld();
        if (screens == nullptr || world == nullptr || controller.IsNull()) {
            return;
        }

        (void)world->With<PlayerController>(controller, [&](PlayerController& pc) noexcept {
            fn(*screens, controller, pc);
            called = true;
        });
    });
    return called;
}

// action을 keys(UE 키 이름)에 묶은 컨텍스트를 PC 평가기에 넣고 다시 만든 뒤 Sync한다.
bool ActionIconBind(InputIconEngine& fixture, Guid action, Span<const char* const> keys) noexcept {
    bool bound = false;
    const bool called = ActionIconWithPlayer(fixture, [&](PlayerScreenUi& screens,
                                                          ObjectHandle controller,
                                                          PlayerController& pc) noexcept {
        input::InputContextBundle bundle(fixture.allocator);
        bundle.id = ActionIconContextId;
        input::InputActionData data(fixture.allocator);
        data.id = action;
        if (!bundle.actions.TryPushBack(Move(data))) {
            return;
        }

        for (const char* key : keys) {
            input::InputBinding binding(fixture.allocator);
            binding.action = action;
            if (!binding.key.TryAssign(key) || !bundle.data.bindings.TryPushBack(Move(binding))) {
                return;
            }
        }

        input::PlayerActionInput& input = pc.ActionInput();
        bound = input.AddContext(Move(bundle), 0) &&
                input.ApplyPendingChanges(input::InputState{}, 0, nullptr);
        screens.Sync(controller, &pc);
    });
    return called && bound;
}

// 첫 플레이어를 Sync한다.
bool ActionIconSync(InputIconEngine& fixture) noexcept {
    return ActionIconWithPlayer(
        fixture, [](PlayerScreenUi& screens, ObjectHandle controller,
                    PlayerController& pc) noexcept { screens.Sync(controller, &pc); });
}

} // namespace

// UG3c2(51.7절 UG3c 1항, "UG3c 구현 세부" 4항): 동작 아이콘은 소유 플레이어 지금 장치의 첫 key로
// 아이콘을 찾아 그림 AssetId를 그린다. 장치·패드 이름이 바뀌면 다시 고르고, 아이콘이 없거나
// alwaysHidden이면 접힌다. 소유 플레이어가 없으면 접힌다. (`ui.input.show_keys`는 Sandbox HUD
// self-test(UG3c4)가 엔진 프레임으로 본다 — 여기서는 빌림을 쥔 채 프레임을 돌리지 않는다.)
TEST(UiWorld_ActionIconFollowsDeviceAndHides) {
    asset_test::AssetEnv env;
    input_asset_test::InputAssetScene scene(env);
    REQUIRE(scene.Ready() && ui::RegisterScreenTypes(env.modules).IsOk());
    REQUIRE(InputIconBuild(scene) && scene.Start());
    InputIconSettingsFixture settings(
        R"({ "InputIcons": { "iconSets": ["/Game/P32", "/Game/P33"] } })");
    REQUIRE(settings.ready);
    InputIconEngine fixture(&settings.config.Context(), true);
    REQUIRE(fixture.Start());
    fixture.UseAssets(*scene.manager);
    REQUIRE(fixture.engine->RunFrame());
    REQUIRE(fixture.Settle());

    constexpr Guid jump{0x55473351, 1};
    const char* const keys[] = {"SpaceBar", "Gamepad_FaceButton_Bottom"};
    REQUIRE(ActionIconBind(fixture, jump, Span<const char* const>(keys, 2)));
    const ObjectHandle player = fixture.client
                                    ->WithInstance([](GameInstance& instance) noexcept {
                                        return instance.LocalPlayerAt(0);
                                    })
                                    .Value();
    ObjectRegistry& objects = fixture.engine->Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    {
        auto root = objects.NewObject<ui::UserWidget>(access, GeneratedType<ui::UserWidget>::Id());
        REQUIRE(root);
        auto hud = objects.ResolveForWrite<ui::UserWidget>(access, root.Value().Handle());
        REQUIRE(hud && hud.Value().Get().Value()->Initialize(objects));
        REQUIRE(hud.Value().Get().Value()->SetOwningPlayer(objects, player));
        auto tree =
            objects.ResolveForWrite<ui::WidgetTree>(access, hud.Value().Get().Value()->Tree());
        REQUIRE(tree);
        auto made = tree.Value().Get().Value()->ConstructWidget(
            objects, GeneratedType<ActionIconWidget>::Id(), "JumpIcon");
        REQUIRE(made);
        REQUIRE(tree.Value().Get().Value()->SetRoot(objects, made.Value().Handle()));
        auto widget = objects.ResolveForWrite<ActionIconWidget>(access, made.Value().Handle());
        REQUIRE(widget);
        ActionIconWidget& icon = *widget.Value().Get().Value();
        icon.SetAction(jump);
        auto element = icon.TakeElement(objects);
        REQUIRE(element);
        const auto& image = ui::StaticElementCast<ui::Image>(*element.Value());
        const ui::UiAssetKey spaceImage{asset_test::FixedId(IconImageSpaceLow).value};
        const ui::UiAssetKey southImage{asset_test::FixedId(IconImageSouthLow).value};
        CHECK(icon.IsIconShown() && image.GetAssetBrush() == spaceImage);
        CHECK(image.GetVisibility() == ui::Visibility::SelfHitTestInvisible);
        CHECK(image.GetBrush().imageSize.x == 48.0f);

        // 패드 XSX: 패드 key의 아이콘으로 바뀐다(다음 Sync의 알림).
        REQUIRE(ActionIconWithPlayer(
            fixture, [](PlayerScreenUi& screens, ObjectHandle, PlayerController&) noexcept {
                CHECK(screens.SetGamepadName("XSX"));
                screens.DeviceState()->SetDevice(ui::ScreenInputDevice::Gamepad);
            }));
        REQUIRE(ActionIconSync(fixture));
        CHECK(icon.IsIconShown() && image.GetAssetBrush() == southImage);

        // 자료에 없는 패드 이름은 아이콘이 없어 접힌다.
        REQUIRE(ActionIconWithPlayer(
            fixture, [](PlayerScreenUi& screens, ObjectHandle, PlayerController&) noexcept {
                CHECK(screens.SetGamepadName("Switch"));
            }));
        REQUIRE(ActionIconSync(fixture));
        CHECK(!icon.IsIconShown() && image.GetVisibility() == ui::Visibility::Collapsed);

        REQUIRE(ActionIconWithPlayer(
            fixture, [](PlayerScreenUi& screens, ObjectHandle, PlayerController&) noexcept {
                screens.DeviceState()->SetDevice(ui::ScreenInputDevice::KeyboardMouse);
            }));
        REQUIRE(ActionIconSync(fixture));
        CHECK(icon.IsIconShown() && image.GetAssetBrush() == spaceImage);
        icon.SetAlwaysHidden(true);
        CHECK(!icon.IsIconShown() && image.GetVisibility() == ui::Visibility::Collapsed);
        icon.SetAlwaysHidden(false);
        CHECK(icon.IsIconShown() && image.GetVisibility() == ui::Visibility::SelfHitTestInvisible);
        hud.Value().Get().Value()->ReleaseElements();
        icon.ReleaseElements();
    }

    // 소유 플레이어가 없는 동작 아이콘은 접힌다(Warning 한 번).
    {
        auto root = objects.NewObject<ui::UserWidget>(access, GeneratedType<ui::UserWidget>::Id());
        REQUIRE(root);
        auto hud = objects.ResolveForWrite<ui::UserWidget>(access, root.Value().Handle());
        REQUIRE(hud && hud.Value().Get().Value()->Initialize(objects));
        auto tree =
            objects.ResolveForWrite<ui::WidgetTree>(access, hud.Value().Get().Value()->Tree());
        REQUIRE(tree);
        auto made = tree.Value().Get().Value()->ConstructWidget(
            objects, GeneratedType<ActionIconWidget>::Id(), "Orphan");
        REQUIRE(made);
        auto widget = objects.ResolveForWrite<ActionIconWidget>(access, made.Value().Handle());
        REQUIRE(widget);
        widget.Value().Get().Value()->SetAction(jump);
        auto element = widget.Value().Get().Value()->TakeElement(objects);
        REQUIRE(element);
        CHECK(!widget.Value().Get().Value()->IsIconShown());
        CHECK(element.Value()->GetVisibility() == ui::Visibility::Collapsed);
        widget.Value().Get().Value()->ReleaseElements();
    }
}

} // namespace rocks
