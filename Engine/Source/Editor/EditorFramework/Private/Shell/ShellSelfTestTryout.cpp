#include "ShellSelfTestTryout.h"

#include "ShellAssets.h"
#include "ShellCapture.h"
#include "ShellCommandSets.h"
#include "ShellLevels.h"
#include "ShellPixelChecks.h"
#include "ShellPreviewText.h"
#include "ShellSparksDebug.h"
#include "ShellTryout.h"
#include "../Tryout/TryoutGameScreen.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Rendering/SceneViewRegistry.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorFramework/Shell/ShellExtensions.h>

#include <Config/ConfigContext.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Engine/Engine.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/GameState.generated.h>
#include <Gameplay/GameState.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Input/InputEvent.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Platform/Clock.h>
#include <UiCore/Geometry.h>
#include <UiCore/Rendering/UiRenderer.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Image.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>
#include <World/Actor.generated.h>
#include <World/Debug/DebugDraw.h>
#include <World/Environment/SkyAtmosphere.generated.h>
#include <World/Environment/SkyAtmosphere.h>
#include <World/Lights/DirectionalLight.generated.h>
#include <World/Lights/DirectionalLight.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace rocks::editor {

namespace {

// 만들 레벨 경로다(다른 self-test 레벨과 겹치지 않는다).
constexpr StringView TryoutSelfTestLevelPath = "/Game/Maps/TryoutSelfTest";
// 레벨에 둘 Actor 수다.
constexpr uint32 TryoutSelfTestActors = 2;
// 새 레벨이 처음부터 가진 Actor 수다(actors 0번의 WorldSettings — Docs/Design/WorldSettings 4.1절).
// Tryout 편입 수는 둔 Actor에 이것을 더한 값이다.
constexpr uint32 TryoutSelfTestLevelActors = 1;
// 셸 문맥에만 넣는 미리보기 언어 값과 그 콘솔 쓰기 이름이다(Tryout 설정 문맥 검사 — 39장 ES4b).
constexpr StringView TryoutSelfTestShellCulture = "ko";
constexpr StringView TryoutSelfTestShellTag = "tryout-self-test";
// self-test 프레임 delta(초)다(STD180 — 실제 시간에 기대지 않는다).
constexpr double TryoutSelfTestFrameSeconds = 1.0 / 60.0;
// 한 검사 단계에서 돌릴 셸 프레임 수다(Tick 한 번이면 되지만 RunFrame도 몇 번 돌린다).
constexpr uint32 TryoutSelfTestFrames = 3;
// World Override 메뉴가 쓰는 Transaction 제목이다(LevelEditor DirectorOverrideTitle — 41장 41.6절
// 1, UE "Set Override Game Mode Class").
constexpr StringView TryoutDirectorOverrideTitle = "Set Override Director Class";
// 스크립트가 멈춘 동안의 주 창 캡처 파일이다(ShellOutputFolder() 안 — 사람·도구가 본다).
constexpr StringView ScriptStoppedFileName = "SparksStopped.ppm";

// 게임 화면 갈무리 파일이다.
constexpr StringView TryoutViewFileName = "TryoutGameView.ppm";
// 게임 화면의 로드를 기다리는 상한(초)이다(판정은 상태로 하고 이 시간은 끝나지 않을 때의 실패
// 판정만이다).
constexpr double TryoutViewReadySeconds = 300.0;
// 그릴 것도 기다릴 것도 없는 프레임이 이만큼 이어지면 장면이 빈 것이다.
constexpr uint32 TryoutViewEmptyFrames = 60;
// 게임 화면 검사의 장면이다: 하늘과 해 아래의 바닥, 카메라 앞의 상자. 플레이어는 원점에서 +X를
// 본다.
constexpr Vec3d TryoutSceneFloorLocation{0.0, 0.0, -150.0};
constexpr Vec3d TryoutSceneFloorScale{100.0, 100.0, 1.0};
constexpr Vec3d TryoutSceneBoxLocation{500.0, 0.0, -100.0};
constexpr double TryoutSceneSunPitch = -40.0;
constexpr double TryoutSceneSunYaw = 30.0;
// 로드가 끝난 뒤 노출과 잔상이 자리 잡을 때까지 더 그릴 프레임 수다.
constexpr uint32 TryoutViewSettleFrames = 90;
constexpr usize TryoutViewPixelBytes = 4;
// 게임 UI를 얹은 화면의 갈무리 파일이다.
constexpr StringView TryoutUiFileName = "TryoutGameUi.ppm";
// 시작 테두리와 마우스 안내 글이 보이는 창이다(눈으로 본다).
constexpr StringView TryoutStartFileName = "TryoutStart.ppm";
constexpr StringView TryoutMouseHintFileName = "TryoutMouseHint.ppm";
constexpr StringView TryoutPanelsFileName = "TryoutPanels.ppm";
constexpr StringView TryoutEjectedFileName = "TryoutEjected.ppm";
constexpr StringView TryoutSimulateFileName = "TryoutSimulate.ppm";
// 게임이 만든 Actor의 이름이다(Outliner가 다른 색으로 보인다).
constexpr StringView TryoutSpawnedLabel = "Spawned By Game";
constexpr StringView TryoutEditedLabel = "Edited In Tryout";
// Outliner가 새 Actor를 모아서 반영할 때까지 도는 프레임 수다.
constexpr uint32 TryoutPanelFrames = 30;
constexpr StringView TryoutNewWindowFileName = "TryoutNewWindow.ppm";
// 함께 띄우는 플레이어 수와 그 창의 갈무리다.
constexpr int32 TryoutSeveralPlayers = 3;
// 그 창의 크기다. 기본 크기(640×480)로는 작은 화면(1024×720)에 창 둘이 나란히 들지 않아 놓는 규칙이
// 겹쳐 놓는다. 어느 화면에서도 나란히 드는 크기로 연다.
constexpr StringView TryoutSmallPlayersTag = "tryout-self-test-players";
constexpr StringView TryoutPlayerWidthTarget = "Editor.Tryout.playerWindowWidth";
constexpr StringView TryoutPlayerHeightTarget = "Editor.Tryout.playerWindowHeight";
constexpr StringView TryoutSmallPlayerWidth = "320";
constexpr StringView TryoutSmallPlayerHeight = "240";
constexpr StringView TryoutPlayerFileNames[] = {"TryoutPlayer0.ppm", "TryoutPlayer1.ppm",
                                                "TryoutPlayer2.ppm"};
// 안내 글이 다 나타났다고 보는 진하기와 기다릴 시간이다. 나타났다 사라지는 6.5초를 넘는다.
constexpr float TryoutMouseHintShownAlpha = 0.9f;
// 실패로 보는 상한이다. 바쁜 컴퓨터는 한 프레임에 몇 초가 걸린다.
constexpr uint64 TryoutMouseHintNanoseconds = 120'000'000'000;
// 닫기를 청한 새 창이 세션을 끝낼 때까지 기다릴 시간이다.
constexpr uint64 TryoutCloseNanoseconds = 30'000'000'000;
// 게임이 화면 왼쪽 위에 놓는 상자의 자리와 크기(UI 단위), 그 색이다.
constexpr Vec4 TryoutUiBadgeRect{40.0f, 40.0f, 240.0f, 60.0f};
constexpr LinearColor TryoutUiBadgeColor{0.0f, 1.0f, 0.0f, 1.0f};
// 반투명 상자다. 창에서 뒤의 장면과 반씩 섞여야 한다.
constexpr Vec4 TryoutUiGlassRect{40.0f, 120.0f, 240.0f, 60.0f};
constexpr LinearColor TryoutUiGlassColor{0.0f, 1.0f, 0.0f, 0.5f};
// 두 프레임 사이의 장면 흔들림(시간 누적)을 받아 주는 차이다.
constexpr int32 TryoutUiBlendTolerance = 24;
// 카메라에서 디버그 글자까지의 거리(cm)다.
constexpr double TryoutUiTextDistance = 300.0;
constexpr uint8 TryoutUiOpaque = 255;
// 한 채널이라도 이 값을 넘으면 검지 않은 픽셀이다.
constexpr uint8 TryoutViewDarkLevel = 24;

// 주 창에 키를 누르고 뗀다(alt면 왼쪽 Alt를 함께 — 초점 경로·창 단위 명령을 거치는 실제 단축키
// 경로다). 키 누름이 처리됐으면 참이다.
bool PressTryoutKey(ui::Application& app, input::Key key, bool alt) noexcept {
    bool routed = true;
    if (alt) {
        routed =
            static_cast<bool>(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftAlt)));
    }

    auto handled = app.RouteKey(0, input::InputEvent::KeyDown(key));
    (void)app.RouteKey(0, input::InputEvent::KeyUp(key));
    if (alt) {
        (void)app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftAlt));
    }

    return routed && handled && handled.Value();
}

// 셸 프레임 하나다(Skip 검사 — 그 프레임의 RunFrame 하나만 본다).
bool StepTryoutFrame(ui::UiWindowSet& windows) noexcept {
    if (auto stepped = windows.Step(); !stepped) {
        Log::Error(LogEditorFramework, "The shell frame failed during the Tryout checks ({Error})",
                   ErrorCodeName(stepped.Error()));
        return false;
    }

    return true;
}

// 셸 프레임을 몇 번 돈다(프레임 갱신이 Tryout Tick을 부른다). 실패는 Error 로그와 거짓이다.
bool StepTryoutFrames(ui::UiWindowSet& windows) noexcept {
    for (uint32 frame = 0; frame < TryoutSelfTestFrames; ++frame) {
        if (!StepTryoutFrame(windows)) {
            return false;
        }
    }

    return true;
}

// Pause·Skip·Resume 검사다(35.14절 5 — Pause 키 → pause·명령 보임 → 게임 시간 멈춤 → Skip 한
// tick → Resume 뒤 다시 진행). 세션은 Running이다.
void CheckTryoutPause(ui::UiWindowSet& windows, ui::Application& app,
                      const ui::CommandList& commands, ShellTryout& tryout,
                      const auto& expect) noexcept {
    TryoutSession* session = tryout.Session();
    World* world = session != nullptr && session->GetEngine() != nullptr
                       ? session->GetEngine()->WorldAt(0)
                       : nullptr;
    if (!expect(world != nullptr, "the Tryout session has a world")) {
        return;
    }

    expect(commands.IsVisible(PlayWorldPauseCommand) && commands.IsEnabled(PlayWorldPauseCommand) &&
               !commands.IsVisible(PlayWorldResumeCommand) &&
               !commands.IsVisible(PlayWorldPlayCommand) &&
               !commands.IsEnabled(PlayWorldSkipCommand),
           "a running session shows Pause and hides Play and Resume, Skip is disabled");
    expect(PressTryoutKey(app, PlayWorldTogglePauseChord.key, false) && tryout.IsPaused() &&
               session->IsPaused() && world->IsPaused(),
           "the Pause key pauses the Tryout session");
    expect(
        !commands.IsVisible(PlayWorldPauseCommand) && commands.IsVisible(PlayWorldResumeCommand) &&
            commands.IsEnabled(PlayWorldResumeCommand) && commands.IsEnabled(PlayWorldSkipCommand),
        "a paused session shows Resume and enables Skip");
    const double paused = world->Clock().GameTimeSeconds();
    const bool held = StepTryoutFrames(windows);
    expect(held && world->Clock().GameTimeSeconds() == paused && !world->LastStep().singleStep &&
               world->LastStep().fixedSteps == 0,
           "the paused Tryout world keeps its game time");

    expect(commands.Execute(PlayWorldSkipCommand), "Skip runs while paused");
    const bool skipped = StepTryoutFrame(windows);
    const double stepped = world->Clock().GameTimeSeconds();
    expect(skipped && world->LastStep().singleStep && world->LastStep().fixedSteps == 1 &&
               stepped > paused,
           "Skip advances exactly one tick on the next shell frame");
    const bool after = StepTryoutFrame(windows);
    expect(after && !world->LastStep().singleStep && world->LastStep().fixedSteps == 0 &&
               world->Clock().GameTimeSeconds() == stepped && tryout.IsPaused(),
           "the session stays paused after Skip");

    TryoutGameScreen* screen = tryout.Screen();
    expect(screen != nullptr && !screen->Input().IsFocused() && !screen->Input().IsMouseCaptured(),
           "a paused session leaves the keyboard and the mouse to the editor");
    expect(commands.Execute(PlayWorldResumeCommand) && !tryout.IsPaused() && !world->IsPaused(),
           "Resume continues the Tryout session");
    expect(screen != nullptr && screen->Input().IsFocused(),
           "Resume gives the keyboard to the game view");
    const bool resumed = StepTryoutFrames(windows);
    expect(resumed && world->Clock().GameTimeSeconds() > stepped,
           "the resumed Tryout world advances its game time");
}

// 스크립트가 디버거에 멈춘 동안의 명령이다(SparksDebugger 7절 DB-D18): Resume과 Stop만 보이고
// 켜진다. 정지는 채널의 기다림으로 흉내 낸다(셸 프레임 밖이라 창은 그리지 않는다 — 그리는 일은
// CheckTryoutStopScreen).
void CheckTryoutScriptStop(const ui::CommandList& commands, ShellTryout& tryout,
                           const auto& expect) noexcept {
    ShellSparksDebug* const debugger = tryout.SparksDebug();
    if (!expect(debugger != nullptr, "the Tryout has a Sparks debugger channel")) {
        return;
    }

    ScriptDebugStop stop;
    stop.path = "Game/Door.spark";
    stop.line = 12;
    debugger->Pump().Stopped(stop);
    expect(tryout.IsScriptStopped() && commands.IsVisible(PlayWorldResumeCommand) &&
               commands.IsEnabled(PlayWorldResumeCommand) &&
               commands.IsEnabled(PlayWorldStopCommand) &&
               !commands.IsVisible(PlayWorldPauseCommand) &&
               !commands.IsEnabled(PlayWorldTogglePauseCommand) &&
               !commands.IsEnabled(PlayWorldSkipCommand),
           "a stopped script leaves only Resume and Stop");
    TryoutGameScreen* const screen = tryout.Screen();
    expect(screen == nullptr || screen->Input().IsSuspended(),
           "a stopped script gives the mouse back to the editor");
    debugger->Pump().Resumed(0);
    expect(screen == nullptr || !screen->Input().IsSuspended(),
           "the Tryout takes input again when the script continues");
    expect(!tryout.IsScriptStopped() && commands.IsVisible(PlayWorldPauseCommand) &&
               !commands.IsVisible(PlayWorldResumeCommand),
           "the commands return when the script continues");
}

// 멈춘 동안의 화면이다(SparksDebugger 7절 DB-D18, 8절 DB6c). 세션 시작 알림은 셸 프레임 갱신
// 안이라 첫 BeginPlay에서 멈춘 것과 같은 자리다. 알림과 그 단추를 그리고 주 창을 캡처한다.
void CheckTryoutStopScreen(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                           ShellTryout& tryout, const auto& expect) noexcept {
    ShellSparksDebug* const debugger = tryout.SparksDebug();
    if (!expect(debugger != nullptr, "the starting Tryout has a Sparks debugger channel")) {
        return;
    }

    ScriptDebugStop stop;
    stop.path = "Game/Door.spark";
    stop.line = 12;
    stop.fault = "IndexOutOfRange";
    debugger->Pump().Stopped(stop);
    expect(windows.CanDrawHeldFrame(), "a script can stop while the Tryout session starts");
    debugger->DrawStopped();
    const SharedPtr<ui::NotificationItem> notice = debugger->Notice().Shown();
    if (expect(static_cast<bool>(notice), "the stop notification is shown")) {
        notice->FinishIntro();
        // 바뀐 크기로 배치한 다음 프레임에 자리가 맞는다.
        debugger->DrawStopped();
        debugger->DrawStopped();
        ShellImage image(allocator);
        auto captured = windows.CaptureWindow(primary, image.rgba, image.width, image.height);
        if (expect(captured.IsOk(), "the main window is captured while the script is stopped")) {
            auto bounds = notice->GetGeometry().WindowBounds();
            const PixelRect rect =
                bounds ? ToPixelRect(bounds.Value(), image.width, image.height) : PixelRect{};
            expect(HasMarksOnOwnBackground(image.View(), rect), "the stop notification is drawn");
            expect(WriteShellCapture(allocator, image, ScriptStoppedFileName),
                   "the stopped script capture is written");
        }
    }

    debugger->Pump().Resumed(0);
    expect(!windows.IsHoldingFrames(), "the shell frame continues after the script");
}

// Tryout World의 Director가 고른 override 형인지 본다(41장 41.6절 1 — Ignis 요청: 유효 override가
// Tryout의 실제 Director가 된다). Director handle과 GameState가 적은 Director 형을 함께 본다.
void CheckTryoutDirector(TryoutSession& session, TypeId director, const auto& expect) noexcept {
    World* world = session.GetEngine() != nullptr && session.GetEngine()->WorldCount() > 0
                       ? session.GetEngine()->WorldAt(0)
                       : nullptr;
    GameplayWorldSubsystem* gameplay =
        world != nullptr ? world->GetSubsystem<GameplayWorldSubsystem>() : nullptr;
    if (!expect(gameplay != nullptr && !gameplay->Director().IsNull() &&
                    !gameplay->GameStateHandle().IsNull(),
                "the Tryout world has a Director and a GameState")) {
        return;
    }

    auto spawned = world->Objects().AcquireType(world->Access(), gameplay->Director());
    auto recorded =
        world->With<GameState>(gameplay->GameStateHandle(),
                               [](GameState& state) noexcept { return state.DirectorType(); });
    expect(spawned && spawned.Value().Schema().id == director && recorded &&
               recorded.Value() == director,
           "the Tryout Director is the World Override class chosen in the Sparks menu");
}

// Stop 뒤 undo 하나가 고른 override를 비우는지 본다(Transaction 하나 — 41.6절 1).
void UndoTryoutDirector(EditorLevelSession& level, const auto& expect) noexcept {
    WorldDocument* document = level.Document();
    World* world = level.GetWorld();
    if (!expect(document != nullptr && world != nullptr, "the Tryout level is still open")) {
        return;
    }

    expect(document->History().NextUndoTitle() == TryoutDirectorOverrideTitle,
           "the last edit is the Director override transaction");
    CommandHeader header;
    header.document = document->Id();
    const bool undone = level.Commands().Undo(header).IsSuccess();
    auto current = world->WithWorldSettings<WorldSettings>(
        [](WorldSettings& settings) noexcept { return settings.directorOverride.Id(); });
    expect(undone && current && current.Value() == TypeId{},
           "one undo clears the Director override chosen in the Sparks menu");
}

// 레벨에 루트가 있는 빈 Actor 하나를 Spawn한다(Outliner self-test와 같은 명령 경로).
bool SpawnTryoutActor(EditorLevelSession& level, uint64& requestId) noexcept {
    const auto header = [&level, &requestId]() noexcept {
        WorldDocument& document = *level.Document();
        return CommandHeader{.requestId = ++requestId,
                             .document = document.Id(),
                             .expectedRevision = document.Revision()};
    };
    SpawnParams params;
    params.level = level.Level();
    const CommandResult spawned =
        level.StructureCommands().SpawnActor(header(), ObjectTypeIdOf<Actor>(), params);
    if (spawned.status != CommandStatus::Success) {
        return false;
    }

    const CommandResult rooted = level.StructureCommands().AddComponent(
        header(), spawned.created, ObjectTypeIdOf<SceneComponent>());
    return rooted.status == CommandStatus::Success;
}

// Tryout 설정 문맥 검사다(39장 STD218·ES4b): Tryout Engine 문맥은 셸 문맥과 다른 Tryout 문맥이고,
// EngineAssets가 에디터 에셋 소스로 읽는다. 셸 문맥에만 미리보기 언어(설정 struct 필드의 콘솔
// 이름 — Localization 8.4절 LZ5e2)를 넣고 Tryout 프레임(Tick)을 직접 돌린 뒤 셸 문맥은 셸 값이고
// Tryout 문맥은 쓰기 전 값 그대로다(Tryout 문맥에 그 설정이 없으면 빈 값 그대로). 프로젝트 파일이
// 미리보기 언어를 정했을 수 있으므로 쓰기 전 값과 비교한다.
// 끝나면(일찍 끝나도) 자기 태그의 대입만 뺀다. 세션은 Running이다.
void CheckTryoutSettings(Allocator& allocator, ShellTryout& tryout, TryoutSession& session,
                         config::ConfigContext* settings, const auto& expect) noexcept {
    Engine* engine = session.GetEngine();
    config::ConfigContext* tryoutSettings = tryout.TryoutSettings();
    if (!expect(engine != nullptr && settings != nullptr && tryoutSettings != nullptr,
                "the Tryout session has its own settings context")) {
        return;
    }

    expect(engine->Settings() == tryoutSettings && tryoutSettings != settings,
           "the Tryout engine reads the Tryout settings context, not the shell one");
    // Tryout Engine·Tryout 설정·셸 설정이 이름 pool 하나를 나눈다(40.12절 SN1a).
    expect(tryoutSettings->Names() == &engine->Names() && settings->Names() == &engine->Names(),
           "the Tryout engine, the Tryout settings and the shell share one name pool");
    const EngineAssetsSubsystem* assets = engine->GetSubsystem<EngineAssetsSubsystem>();
    expect(assets != nullptr && assets->Stats().editorSource,
           "the Tryout engine reads assets from the editor asset source");
    String shellBefore(allocator);
    String tryoutBefore(allocator);
    const bool copied = shellBefore.TryAssign(ReadPreviewCultureSetting(*settings)).IsOk() &&
                        tryoutBefore.TryAssign(ReadPreviewCultureSetting(*tryoutSettings)).IsOk();

    if (!expect(copied && shellBefore.View() != TryoutSelfTestShellCulture,
                "the preview culture before the check is kept and is not the shell-only value")) {
        return;
    }

    const bool written = settings
                             ->AddAssignment(config::ConfigLayer::Console, TryoutSelfTestShellTag,
                                             PreviewCultureSettingName, TryoutSelfTestShellCulture)
                             .IsOk() &&
                         settings->Sync().IsOk();
    if (expect(written && ReadPreviewCultureSetting(*settings) == TryoutSelfTestShellCulture,
               "the shell settings take a shell-only preview culture")) {
        tryout.Tick();
        expect(ReadPreviewCultureSetting(*settings) == TryoutSelfTestShellCulture,
               "the shell settings keep the shell value after a Tryout frame");
        expect(ReadPreviewCultureSetting(*tryoutSettings) == tryoutBefore.View(),
               "the Tryout settings do not see the shell-only value");
    }

    expect(settings->Unset(config::ConfigLayer::Console, TryoutSelfTestShellTag).IsOk() &&
               settings->Sync().IsOk() &&
               ReadPreviewCultureSetting(*settings) == shellBefore.View(),
           "the shell-only preview culture is removed");
}

// Tryout 확장 검사다(Docs/Design/AudioSystem 3.60c.3절): 등록된 확장의 EngineSubsystem이 모두 세션
// Engine에 있고, 셸 프레임 밖에서 세션에 닿는다.
void CheckTryoutExtensions(const ShellExtensions& extensions, const Engine& engine,
                           const auto& expect) noexcept {
    for (usize at = 0; at < extensions.TryoutExtensionCount(); ++at) {
        const SharedPtr<const TryoutExtension> extension =
            extensions.FindTryoutExtension(extensions.TryoutExtensionHandleAt(at));
        expect(extension->subsystem.key == nullptr ||
                   engine.FindSubsystem(extension->subsystem.key) != nullptr,
               "the Tryout engine has the engine subsystem of every Tryout extension");
    }

    ShellTryoutHost* host = extensions.Tryout();
    if (!expect(host != nullptr, "the shell gives its Tryout to feature modules")) {
        return;
    }

    Engine* reached = nullptr;
    ErrorCode nested = ErrorCode::None;
    const auto run =
        Delegate<void(Engine&)>::CreateLambda([&reached, &nested, host](Engine& found) noexcept {
            reached = &found;
            nested =
                host->RunInSession(Delegate<void(Engine&)>::CreateLambda([](Engine&) noexcept {}))
                    .Error();
        });
    expect(host->RunInSession(run).IsOk() && reached == &engine && nested == ErrorCode::Busy,
           "feature modules reach the running Tryout engine, but not from inside such a call");
}

// 세션마다 받은 알림을 세는 Tryout 확장이다.
struct TryoutNotices {
    Result<ShellExtensionToken> Register(ShellExtensions& extensions) noexcept {
        TryoutNotices* self = this;
        ShellExtensions* registry = &extensions;
        return extensions.RegisterTryoutExtension(
            {.owner = "SelfTest",
             .started = Delegate<void(Engine&)>::CreateLambda([self](Engine& engine) noexcept {
                 ++self->started;
                 self->running = &engine;
                 self->whenStarted.ExecuteIfBound();
             }),
             .ending = Delegate<void(Engine&)>::CreateLambda([self,
                                                              registry](Engine& engine) noexcept {
                 ++self->ended;
                 self->matched = self->matched && self->running == &engine;
                 self->running = nullptr;
                 // 끝 처리 안에서는 세션에 다시 닿지 않는다.
                 ShellTryoutHost* host = registry->Tryout();
                 self->matched =
                     self->matched && host != nullptr &&
                     host->RunInSession(Delegate<void(Engine&)>::CreateLambda([](Engine&) noexcept {
                         })).Error() == ErrorCode::Busy;
             })});
    }

    // sessions번째 세션까지 시작과 끝이 한 번씩 왔는지다.
    bool Ended(uint32 sessions) const noexcept {
        return started == sessions && ended == sessions && matched;
    }

    uint32 started = 0;
    uint32 ended = 0;
    Engine* running = nullptr;
    // 시작 알림 안에서 더 할 일이다(비우면 없음).
    Delegate<void()> whenStarted;
    // 끝 알림이 시작한 그 Engine과 왔고 그 안의 RunInSession이 Busy였다.
    bool matched = true;
};

// 세션이 끝나는 길마다 확장이 끝 알림을 한 번 받는지 본다(Stop은 앞에서 봤다). 재시작, 게임의
// 끝내기 요청, 확장을 놓기 차례다. 끝나면 세션이 없다.
void CheckTryoutEndings(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                        ShellTryout& tryout, ShellExtensions& extensions, TryoutNotices& notices,
                        ShellExtensionToken& token, const auto& expect) noexcept {
    // 두 번째 세션은 시작하다가 스크립트에서 멈춘다.
    notices.whenStarted = Delegate<void()>::CreateLambda(
        [&]() noexcept { CheckTryoutStopScreen(allocator, windows, primary, tryout, expect); });
    tryout.RequestPlay();
    const bool replayed = StepTryoutFrames(windows);
    notices.whenStarted = {};
    expect(replayed && tryout.CanStop() && notices.started == 2 && notices.ended == 1,
           "a Tryout extension hears about the second session");
    tryout.RequestRestart();
    const bool restarted = StepTryoutFrames(windows);
    expect(restarted && tryout.CanStop() && notices.started == 3 && notices.ended == 2,
           "a restart ends one Tryout session and starts another for the extension");

    if (TryoutSession* session = tryout.Session(); session != nullptr) {
        session->GetEngine()->RequestExit();
    }

    const bool exited = StepTryoutFrames(windows);
    expect(exited && tryout.Session() == nullptr && notices.Ended(3),
           "the extension hears once that the game asked to exit");

    // 기능 모듈이 내려갈 때처럼 등록을 놓으면 다음 프레임을 기다리지 않고 끝난다.
    tryout.RequestPlay();
    const bool again = StepTryoutFrames(windows);
    expect(again && tryout.CanStop(), "Tryout runs before the extension is released");
    token.Reset();
    expect(tryout.Session() == nullptr && notices.Ended(4),
           "releasing a Tryout extension ends its session at once");
    ShellTryoutHost* host = extensions.Tryout();
    expect(host != nullptr &&
               host->RunInSession(Delegate<void(Engine&)>::CreateLambda([](Engine&) noexcept {
                   })).Error() == ErrorCode::NotReady,
           "feature modules cannot reach a Tryout session that ended");
}

// 세션의 게임 World다(없으면 null).
World* TryoutGameWorld(ShellTryout& tryout) noexcept {
    TryoutSession* session = tryout.Session();
    Engine* engine = session != nullptr ? session->GetEngine() : nullptr;
    return engine != nullptr && engine->WorldCount() > 0 ? engine->WorldAt(0) : nullptr;
}

// player의 게임 화면이 장면의 메시를 모두 그리고, 게임 글꼴을 포함해 로드가 남지 않을 때까지 셸
// 프레임을 돈다. 세션이 끝나거나 상한을 넘거나 장면이 비어 있으면 거짓이다.
bool StepUntilTryoutViewReady(ui::UiWindowSet& windows, TryoutPlayer& player,
                              const ShellSceneRendering& scenes) noexcept {
    const uint64 frequency = platform::MonotonicTickFrequency();
    const uint64 start = platform::MonotonicTicks();
    uint32 emptyFrames = 0;
    while (static_cast<double>(platform::MonotonicTicks() - start) <
           TryoutViewReadySeconds * static_cast<double>(frequency)) {
        if (!StepTryoutFrame(windows)) {
            return false;
        }

        const TryoutGameScreen* screen = player.Screen();
        const Engine* engine =
            player.Session() != nullptr ? player.Session()->GetEngine() : nullptr;
        const World* world =
            engine != nullptr && engine->WorldCount() > 0 ? engine->WorldAt(0) : nullptr;
        const auto* loader =
            world != nullptr ? world->GetSubsystem<ComponentAssetLoader>() : nullptr;
        if (screen == nullptr || screen->View() == nullptr || loader == nullptr) {
            return false;
        }

        // 메시가 렌더러에 가지 못하면(렌더 캐시가 잡지 못함) 기다리는 프리미티브가 남는다.
        const auto* drawn = world->GetSubsystem<RenderSceneSubsystem>();
        if (drawn == nullptr) {
            return false;
        }

        const bool settled = screen->View()->HasImage() && !screen->IsLoadingFonts() &&
                             !loader->HasPendingAssets() && !scenes.IsContentLoading() &&
                             drawn->PendingPrimitives() == 0;
        if (settled && drawn->LivePrimitives() > 0) {
            return true;
        }

        emptyFrames = settled ? emptyFrames + 1 : 0;
        if (emptyFrames >= TryoutViewEmptyFrames) {
            Log::Error(LogEditorFramework, "The Tryout level has no meshes to draw");
            return false;
        }
    }

    return false;
}

// 주 플레이어의 화면을 기다린다.
bool StepUntilTryoutViewReady(ui::UiWindowSet& windows, ShellTryout& tryout,
                              const ShellSceneRendering& scenes) noexcept {
    return StepUntilTryoutViewReady(windows, tryout.Players().Primary(), scenes);
}

// 픽셀 절반 이상이 검지 않은지다(rgba는 픽셀마다 4 byte).
bool IsMostlyLit(const Array<uint8>& rgba) noexcept {
    usize lit = 0;
    for (usize at = 0; at + TryoutViewPixelBytes <= rgba.Size(); at += TryoutViewPixelBytes) {
        const bool dark = rgba[at] <= TryoutViewDarkLevel && rgba[at + 1] <= TryoutViewDarkLevel &&
                          rgba[at + 2] <= TryoutViewDarkLevel;
        lit += dark ? 0 : 1;
    }

    return !rgba.IsEmpty() && lit * TryoutViewPixelBytes * 2 >= rgba.Size();
}

// 편집 레벨에 놓는 게임 화면 검사의 장면이다. 다 놓지 못했으면 놓은 것만 있다.
struct TryoutScene {
    ObjectHandle floor{};
    ObjectHandle box{};
    ObjectHandle sun{};
    ObjectHandle sky{};
};

ObjectHandle PlaceTryoutMesh(Allocator& allocator, World& world, AssetId shape, const Vec3d& at,
                             const Vec3d& scale) noexcept {
    auto placed = world.SpawnActor<StaticMeshActor>(
        SpawnParams::At(Transform(Quatd(), at, scale), world.MainLevel()));
    if (!placed) {
        return {};
    }

    const auto part =
        world.With<StaticMeshActor>(placed.Value(), [](StaticMeshActor& actor) noexcept {
            return actor.StaticMeshComponentHandle();
        });
    const auto shown = part ? world.With<StaticMeshComponent>(
                                  part.Value(),
                                  [&allocator, shape](StaticMeshComponent& component) noexcept {
                                      SoftObjectRef<StaticMesh> mesh(allocator);
                                      return mesh.TryAssign(shape, "").IsOk() &&
                                             component.SetStaticMesh(mesh).IsOk();
                                  })
                            : Result<bool>::Failure(part.Error());
    return shown && shown.Value() ? placed.Value() : ObjectHandle{};
}

bool PlaceTryoutScene(Allocator& allocator, World& world, AssetId box,
                      TryoutScene& scene) noexcept {
    const ObjectHandle level = world.MainLevel();
    const Quatd toward =
        Rotator<double>(TryoutSceneSunPitch, TryoutSceneSunYaw, 0.0).ToQuaternion();
    auto sun = world.SpawnActor<DirectionalLight>(
        SpawnParams::At(Transform(toward, Vec3d(), Vec3d::One()), level));
    auto sky = world.SpawnActor<SkyAtmosphere>(SpawnParams::At(Transform(), level));
    scene.sun = sun ? sun.Value() : ObjectHandle{};
    scene.sky = sky ? sky.Value() : ObjectHandle{};
    scene.floor =
        PlaceTryoutMesh(allocator, world, box, TryoutSceneFloorLocation, TryoutSceneFloorScale);
    scene.box = PlaceTryoutMesh(allocator, world, box, TryoutSceneBoxLocation, Vec3d::One());
    return sun && sky && !scene.floor.IsNull() && !scene.box.IsNull() && world.Settle();
}

// 뒤의 검사가 처음의 빈 레벨을 보게 한다.
bool RemoveTryoutScene(World& world, const TryoutScene& scene) noexcept {
    bool removed = true;
    const ObjectHandle actors[] = {scene.floor, scene.box, scene.sun, scene.sky};
    for (const ObjectHandle actor : actors) {
        removed = (actor.IsNull() || world.DestroyActor(actor)) && removed;
    }

    return world.Settle() && removed;
}

// 창 캡처에서 게임 화면의 position(게임 UI 좌표)에 있는 픽셀이다. 캡처 밖이면 비어 있다.
Span<const uint8> TryoutWindowPixel(const ShellImage& image, const TryoutGameView& view,
                                    Vec2 position) noexcept {
    const ui::AffineTransform2D& placed = view.GetGeometry().render;
    const auto column = static_cast<int64>(placed.tx + position.x);
    const auto row = static_cast<int64>(placed.ty + position.y);
    if (column < 0 || row < 0 || column >= static_cast<int64>(image.width) ||
        row >= static_cast<int64>(image.height)) {
        return {};
    }

    const usize at =
        static_cast<usize>(row * static_cast<int64>(image.width) + column) * TryoutViewPixelBytes;
    return at + TryoutViewPixelBytes <= image.rgba.Size()
               ? Span<const uint8>(image.rgba.Data() + at, TryoutViewPixelBytes)
               : Span<const uint8>();
}

// 게임이 화면에 상자를, 카메라 앞에 디버그 글자를 놓으면 다음 프레임의 게임 UI 텍스처에 둘 다
// 그려지고 나머지는 투명한지 본다. 세션은 Running이고 게임 화면이 보인다.
void CheckTryoutGameUi(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                       ShellTryout& tryout, const auto& expect) noexcept {
    TryoutGameScreen* screen = tryout.Screen();
    World* world = TryoutGameWorld(tryout);
    GameViewportUi* viewport = screen != nullptr ? screen->Input().Viewport() : nullptr;
    if (!expect(viewport != nullptr && world != nullptr && screen->Camera() != nullptr,
                "the Tryout game has a UI viewport")) {
        return;
    }

    auto badge = SharedPtr<ui::Image>::TryMake(allocator, allocator);
    auto glass = SharedPtr<ui::Image>::TryMake(allocator, allocator);
    ui::Brush brush;
    brush.tint = TryoutUiBadgeColor;
    ui::Brush glassBrush;
    glassBrush.tint = TryoutUiGlassColor;
    const CameraView& camera = screen->Camera()->view;
    const Vec3d ahead =
        camera.location + camera.rotation.RotateVector(Vec3d(TryoutUiTextDistance, 0.0, 0.0));
    Result<void> placed = Result<void>::Failure(ErrorCode::NotReady);
    if (badge && glass && badge.Value()->SetBrush(brush) && glass.Value()->SetBrush(glassBrush)) {
        const auto place = [&placed, viewport, world, &badge, &glass, &ahead]() noexcept {
            const SharedPtr<ui::AnchorCanvas> layer = viewport->FullScreenLayer();
            placed = layer->TryAddSlot(badge.Value(),
                                       {.offset = TryoutUiBadgeRect, .alignment = Vec2()});
            if (placed) {
                placed = layer->TryAddSlot(glass.Value(),
                                           {.offset = TryoutUiGlassRect, .alignment = Vec2()});
            }

            DrawDebugString(*world, ahead, "Tryout debug text");
        };
        (void)tryout.RunInSession(
            Delegate<void(Engine&)>::CreateLambda([&place](Engine&) noexcept { place(); }));
    }

    if (!expect(placed && StepTryoutFrames(windows), "the Tryout game places its UI")) {
        return;
    }

    // 배치된 상자의 가운데는 불투명한 초록이고, 상자를 지운 그림에도 글자가 남아야 한다.
    const ui::UiTextureId texture = screen->View()->GameUi();
    const IntVec2 size = screen->View()->PixelSize();
    Array<uint8> rgba(allocator);
    const auto capture = [&windows, &rgba](ui::UiTextureId target) noexcept {
        ui::UiRenderer& renderer = windows.Renderer();
        auto requested = renderer.RequestCapture(target);
        return requested && renderer.WaitCapture(requested.Value()) &&
               renderer.TakeCapture(requested.Value(), rgba);
    };
    if (!expect(!texture.IsNull() && capture(texture) &&
                    rgba.Size() == static_cast<usize>(size.x) * static_cast<usize>(size.y) *
                                       TryoutViewPixelBytes,
                "the Tryout game UI has a texture of the view size")) {
        return;
    }

    const float scale = viewport->Scale();
    const auto column =
        static_cast<usize>((TryoutUiBadgeRect.x + TryoutUiBadgeRect.z * 0.5f) * scale);
    const auto row = static_cast<usize>((TryoutUiBadgeRect.y + TryoutUiBadgeRect.w * 0.5f) * scale);
    const usize at = (row * static_cast<usize>(size.x) + column) * TryoutViewPixelBytes;
    expect(at + TryoutViewPixelBytes <= rgba.Size() && rgba[at] == 0 &&
               rgba[at + 1] == TryoutUiOpaque && rgba[at + 3] == TryoutUiOpaque,
           "the Tryout game UI draws the widget of the game");
    ShellImage image(allocator);
    expect(CaptureShellWindow(windows, primary, image) &&
               WriteShellCapture(allocator, image, TryoutUiFileName),
           "the window with the Tryout game UI is captured");
    const auto centerOf = [scale](const Vec4& rect) noexcept {
        return Vec2((rect.x + rect.z * 0.5f) * scale, (rect.y + rect.w * 0.5f) * scale);
    };
    const Vec2 glassCenter = centerOf(TryoutUiGlassRect);
    const Span<const uint8> solid =
        TryoutWindowPixel(image, *screen->View(), centerOf(TryoutUiBadgeRect));
    expect(!solid.IsEmpty() && solid[0] == 0 && solid[1] == TryoutUiOpaque && solid[2] == 0,
           "the window shows the game UI in front of the game scene");

    (void)tryout.RunInSession(
        Delegate<void(Engine&)>::CreateLambda([viewport, &badge, &glass](Engine&) noexcept {
            (void)viewport->FullScreenLayer()->RemoveChild(*badge.Value());
            (void)viewport->FullScreenLayer()->RemoveChild(*glass.Value());
        }));
    const bool stepped = StepTryoutFrames(windows) && capture(texture);
    // 반투명 상자는 상자가 없을 때의 장면과 창의 감마 공간에서 반씩 섞여야 한다.
    ShellImage bare(allocator);
    const bool compared = stepped && CaptureShellWindow(windows, primary, bare);
    const Span<const uint8> behind = TryoutWindowPixel(bare, *screen->View(), glassCenter);
    const Span<const uint8> mixed = TryoutWindowPixel(image, *screen->View(), glassCenter);
    bool blended = compared && !behind.IsEmpty() && !mixed.IsEmpty();
    for (usize channel = 0; blended && channel < 3; ++channel) {
        const int32 front = channel == 1 ? TryoutUiOpaque : 0;
        const int32 expected = (front + behind[channel]) / 2;
        blended =
            math::Abs(expected - static_cast<int32>(mixed[channel])) <= TryoutUiBlendTolerance;
    }

    expect(blended, "a translucent game widget mixes with the game scene");
    usize covered = 0;
    for (usize pixel = 3; pixel < rgba.Size(); pixel += TryoutViewPixelBytes) {
        covered += rgba[pixel] != 0 ? 1 : 0;
    }

    expect(stepped && covered > 0 && covered * TryoutViewPixelBytes * 2 < rgba.Size(),
           "the Tryout game UI draws the debug text over a transparent background");
    (void)tryout.RunInSession(Delegate<void(Engine&)>::CreateLambda(
        [world](Engine&) noexcept { FlushDebugStrings(*world); }));
}

// Outliner와 Inspector가 게임 World를 보이는지 본다(54.4절). 게임이 Actor를 만들면 그것을 골라
// 갈무리한다.
// 편집 이름과 되돌리기다(54.4절): 게임 World의 Actor는 편집 World의 짝과 이름이 같고, 창의 Ctrl+Z는
// 게임 World의 값만 되돌린다.
void CheckTryoutUndo(Allocator& allocator, ui::Application& app, ShellTryout& tryout,
                     ObjectHandle spawned, const auto& expect) noexcept {
    EditorWorldView& view = tryout.PanelWorld();
    World& game = *view.GetWorld();
    World* const edit = view.EditorSource().GetWorld();
    WorldDocument* const document = view.EditorSource().Document();
    if (!expect(edit != nullptr && document != nullptr, "the edited level is still open")) {
        return;
    }

    usize named = 0;
    bool same = true;
    edit->ForEachActor([&](ObjectHandle actor) noexcept {
        const ObjectHandle counterpart = game.FindActorByEntityId(edit->GetEntityId(actor));
        auto source = edit->Resolve<Actor>(actor);
        auto target = game.Resolve<Actor>(counterpart);
        if (!source || !target) {
            return;
        }

        auto original = source.Value().Get();
        auto copy = target.Value().Get();
        if (original && copy && !original.Value()->Label().IsEmpty()) {
            ++named;
            same = same && copy.Value()->Label() == original.Value()->Label();
        }
    });
    expect(named > 0 && same, "the actors of the running game keep their editor names");

    PropertyPathBuffer path;
    FieldValue value(allocator);
    value.kind = ValueKind::Utf8String;
    const ObjectHandle targets[] = {spawned};
    CommandHeader header;
    header.document = view.Document()->Id();
    const uint64 revision = document->Revision();
    const auto labeled = [&](StringView label) noexcept {
        auto equal = game.With<Actor>(
            spawned, [label](Actor& actor) noexcept { return actor.Label() == label; });
        return equal && equal.Value();
    };
    expect(ParsePropertyPath(game.Objects(), game.Access(), spawned, Actor::LabelFieldName, path) &&
               value.string.TryAssign(TryoutEditedLabel) &&
               view.Commands().SetProperty(header, targets, path.View(), value).IsSuccess() &&
               labeled(TryoutEditedLabel),
           "a value of the running game can be edited");
    // 게임 화면이 초점이면 키는 게임의 것이다.
    (void)app.SetFocus(0, SharedPtr<ui::Element>{});
    (void)app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl));
    (void)app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Z));
    (void)app.RouteKey(0, input::InputEvent::KeyUp(input::Key::Z));
    (void)app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl));
    expect(labeled(TryoutSpawnedLabel) && document->Revision() == revision,
           "Ctrl+Z undoes the edit of the running game and leaves the edited level alone");
}

void CheckTryoutPanels(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                       ShellTryout& tryout, const auto& expect) noexcept {
    EditorWorldView& view = tryout.PanelWorld();
    World* world = TryoutGameWorld(tryout);
    if (!expect(world != nullptr && view.ShowsTryout() && view.GetWorld() == world &&
                    view.Document() != nullptr,
                "the editor panels show the world of the running game")) {
        return;
    }

    ObjectHandle spawned{};
    (void)tryout.RunInSession(
        Delegate<void(Engine&)>::CreateLambda([world, &spawned](Engine&) noexcept {
            auto actor = world->SpawnActor<Actor>();
            if (actor && world->With<Actor>(actor.Value(), [](Actor& value) noexcept {
                    return value.SetLabel(TryoutSpawnedLabel);
                })) {
                spawned = actor.Value();
            }
        }));
    if (!expect(!spawned.IsNull(), "the running game spawns an actor")) {
        return;
    }

    CommandHeader header;
    header.document = view.Document()->Id();
    const ObjectHandle handles[] = {spawned};
    expect(view.Commands()
               .Select(header, SelectionEdit{.mode = SelectionMode::Replace, .handles = handles})
               .IsSuccess(),
           "an actor of the running game can be selected");
    expect(!view.StructureCommands().DestroyObjects(header, handles).IsSuccess() &&
               !world->IsPendingDestroy(spawned),
           "the editor cannot delete an actor of the running game");
    bool stepped = true;
    for (uint32 frame = 0; frame < TryoutPanelFrames; ++frame) {
        stepped = stepped && StepTryoutFrame(windows);
    }

    ShellImage image(allocator);
    expect(stepped && CaptureShellWindow(windows, primary, image) &&
               WriteShellCapture(allocator, image, TryoutPanelsFileName),
           "the window with the panels of the running game is captured");
    CheckTryoutUndo(allocator, primary.App(), tryout, spawned, expect);
    // 게임이 지우면 선택에서 빠진다.
    (void)tryout.RunInSession(Delegate<void(Engine&)>::CreateLambda(
        [world, spawned](Engine&) noexcept { (void)world->DestroyActor(spawned); }));
    expect(StepTryoutFrames(windows) && view.Document() != nullptr &&
               view.Document()->Selection().Count() == 0,
           "an actor the game destroyed leaves the selection");
}

// 조종 놓기와 잡기다(54.5절): F8로 놓으면 레벨 viewport가 게임 World를 편집 화면으로 보이고 편집
// World에서 고른 Actor의 짝이 골라진다. 다시 누르면 게임 화면이 돌아오고 선택이 빈다.
void CheckTryoutEject(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                      ShellTryout& tryout, ShellSceneRendering& scenes,
                      const auto& expect) noexcept {
    EditorWorldView& view = tryout.PanelWorld();
    World* const world = TryoutGameWorld(tryout);
    EditorWorldSource& editor = view.EditorSource();
    World* const edit = editor.GetWorld();
    if (!expect(world != nullptr && edit != nullptr && view.Document() != nullptr,
                "both worlds are open before ejecting")) {
        return;
    }

    // 두 World에 모두 있는 Actor 하나를 편집 World에서 고른다.
    ObjectHandle picked{};
    Guid entity;
    edit->ForEachActor([&](ObjectHandle actor) noexcept {
        const Guid id = edit->GetEntityId(actor);
        const ObjectHandle counterpart = world->FindActorByEntityId(id);
        if (picked.IsNull() && editor.Document()->IsSelectable(actor) && !counterpart.IsNull() &&
            view.Document()->IsSelectable(counterpart)) {
            picked = actor;
            entity = id;
        }
    });
    CommandHeader header;
    header.document = editor.Document()->Id();
    const ObjectHandle handles[] = {picked};
    expect(!picked.IsNull() && editor.Commands()
                                   .Select(header, SelectionEdit{.mode = SelectionMode::Replace,
                                                                 .handles = handles})
                                   .IsSuccess(),
           "an actor of the edited level is selected before ejecting");

    const SharedPtr<const ui::CommandList> commands = tryout.CommandList();
    expect(commands->IsEnabled(PlayWorldPossessEjectCommand) &&
               commands->LabelOf(PlayWorldPossessEjectCommand).SourcePattern() == "Eject",
           "the tool bar offers to eject the player");
    ui::Application& app = primary.App();
    const bool pressed = PressTryoutKey(app, PlayWorldPossessEjectChord.key, false);
    bool stepped = StepTryoutFrames(windows);
    const TryoutGameScreen* screen = tryout.Screen();
    if (!expect(pressed && stepped && tryout.IsEjected() && screen != nullptr &&
                    ui::Application::Find(*screen->View()) == nullptr &&
                    scenes.Views().ViewCount(*world) == 2 && scenes.Views().ViewCount(*edit) == 0,
                "F8 shows the game world in the level viewport")) {
        return;
    }

    const Span<const ObjectHandle> selected = view.Document()->Selection().Elements();
    expect(selected.Size() == 1 && world->GetEntityId(selected[0]) == entity,
           "ejecting selects the counterpart of the selected actor");
    expect(commands->LabelOf(PlayWorldPossessEjectCommand).SourcePattern() == "Possess",
           "the tool bar offers to possess the player");
    const double ejectedAt = world->Clock().GameTimeSeconds();
    for (uint32 frame = 0; frame < TryoutPanelFrames; ++frame) {
        stepped = stepped && StepTryoutFrame(windows);
    }

    expect(stepped && world->Clock().GameTimeSeconds() > ejectedAt,
           "the game keeps running after ejecting");
    ShellImage image(allocator);
    expect(CaptureShellWindow(windows, primary, image) &&
               WriteShellCapture(allocator, image, TryoutEjectedFileName),
           "the window with the ejected view is captured");

    expect(PressTryoutKey(app, PlayWorldPossessEjectChord.key, false) &&
               StepTryoutFrames(windows) && !tryout.IsEjected() && tryout.Screen() != nullptr &&
               ui::Application::Find(*tryout.Screen()->View()) == &app &&
               scenes.Views().ViewCount(*edit) == 1 && view.Document()->Selection().Count() == 0,
           "F8 again gives the game view back");
    expect(StepUntilTryoutViewReady(windows, tryout, scenes), "the game view draws again");
    // 놓은 채 끝나는 길은 뒤이은 Stop이 지난다.
    expect(PressTryoutKey(app, PlayWorldPossessEjectChord.key, false) &&
               StepTryoutFrames(windows) && tryout.IsEjected(),
           "the player can be ejected twice");
}

// 첫 플레이어에게 폰이 있는지다.
bool TryoutPlayerHasPawn(World& world) noexcept {
    const auto* gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    if (gameplay == nullptr || gameplay->Controllers().Size() == 0) {
        return false;
    }

    auto pawn = world.With<Controller>(gameplay->Controllers()[0], [](Controller& value) noexcept {
        return !value.PawnHandle().IsNull();
    });
    return pawn && pawn.Value();
}

// Simulate다(54.6절): Alt+S가 조종을 놓은 화면으로 시작하고 플레이어는 폰이 없다. F8로 처음 잡을 때
// 폰이 생긴다.
void CheckTryoutSimulate(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                         ShellTryout& tryout, ShellSceneRendering& scenes,
                         const Delegate<bool()>& checkEjected, const auto& expect) noexcept {
    const SharedPtr<const ui::CommandList> commands = tryout.CommandList();
    expect(commands->IsVisible(PlayWorldSimulateCommand) &&
               commands->IsEnabled(PlayWorldSimulateCommand),
           "the tool bar offers Simulate when nothing runs");
    ui::Application& app = primary.App();
    // 키가 다른 요소로 갔는지, 받은 명령이 시작을 청하지 못했는지, 시작이 실패했는지를 가른다.
    const bool pressed = PressTryoutKey(app, PlayWorldSimulateChord.key, true);
    expect(pressed, "Alt+S is handled in the main window");
    expect(tryout.IsTryoutInProgress(), "Alt+S asks for a Tryout session");
    bool stepped = StepTryoutFrames(windows);
    World* const world = TryoutGameWorld(tryout);
    expect(stepped && world != nullptr, "the session of Alt+S runs");
    if (expect(pressed && stepped && world != nullptr && tryout.IsEjected() &&
                   scenes.Views().ViewCount(*world) == 2,
               "Alt+S starts with the ejected view")) {
        expect(!TryoutPlayerHasPawn(*world), "the simulated player only spectates");
        expect(!commands->IsVisible(PlayWorldSimulateCommand) &&
                   !commands->IsEnabled(PlayWorldSimulateCommand),
               "Simulate is off while the player is ejected");
        const double startedAt = world->Clock().GameTimeSeconds();
        for (uint32 frame = 0; frame < TryoutPanelFrames; ++frame) {
            stepped = stepped && StepTryoutFrame(windows);
        }

        ShellImage image(allocator);
        expect(stepped && world->Clock().GameTimeSeconds() > startedAt &&
                   CaptureShellWindow(windows, primary, image) &&
                   WriteShellCapture(allocator, image, TryoutSimulateFileName),
               "the window with the simulated level is captured");
        expect(checkEjected.Execute(), "the ejected level viewport edits the running game");
        expect(PressTryoutKey(app, PlayWorldPossessEjectChord.key, false) &&
                   StepTryoutFrames(windows) && !tryout.IsEjected() && TryoutPlayerHasPawn(*world),
               "possessing for the first time gives the player a pawn");
        // 도는 중의 Alt+S는 조종 놓기다.
        expect(commands->Execute(PlayWorldSimulateCommand) && StepTryoutFrames(windows) &&
                   tryout.IsEjected() && TryoutPlayerHasPawn(*world),
               "Simulate ejects the player of a running session");
        // 놓은 동안의 Play는 다시 잡는다(세션을 새로 시작하지 않는다).
        expect(commands->Execute(PlayWorldPlayCommand) && StepTryoutFrames(windows) &&
                   !tryout.IsEjected() && TryoutGameWorld(tryout) == world,
               "Play possesses the player of an ejected session");
    }

    tryout.RequestStop();
    expect(StepTryoutFrames(windows) && !tryout.HasSession(), "the simulation stops");
}

// 시작 테두리와 마우스 안내 글이다(53.5b절). 안내 글은 시작한 뒤 1.5초에 걸쳐 나타난다.
void CheckTryoutStart(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                      ShellTryout& tryout, const auto& expect) noexcept {
    ShellImage image(allocator);
    expect(CaptureShellWindow(windows, primary, image) &&
               WriteShellCapture(allocator, image, TryoutStartFileName),
           "the window that just started Tryout is captured");
    bool stepped = true;
    bool shown = false;
    const uint64 hintDeadline = platform::MonotonicNanoseconds() + TryoutMouseHintNanoseconds;
    while (stepped && !shown && platform::MonotonicNanoseconds() < hintDeadline) {
        stepped = StepTryoutFrame(windows);
        const TryoutGameScreen* screen = tryout.Screen();
        const TryoutMouseHint* hint = screen != nullptr ? screen->MouseHint() : nullptr;
        shown = hint != nullptr && hint->GetVisibility() == ui::Visibility::HitTestInvisible &&
                hint->Alpha() >= TryoutMouseHintShownAlpha;
    }

    if (expect(stepped && shown, "the game view tells how to give the mouse to the game")) {
        expect(CaptureShellWindow(windows, primary, image) &&
                   WriteShellCapture(allocator, image, TryoutMouseHintFileName),
               "the window with the mouse hint is captured");
    }
}

// 새 창에서 Play다(53.5c절): 게임 화면이 새 창에 서고, 크기가 설정과 같고, 창 닫기가 세션을 끝낸다.
void CheckTryoutNewWindow(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                          ShellTryout& tryout, ShellSceneRendering& scenes,
                          const auto& expect) noexcept {
    const TryoutPlayMode before = tryout.PlayMode();
    const SharedPtr<const ui::CommandList> commands = tryout.CommandList();
    expect(commands->Execute(PlayWorldPlayInNewWindowCommand) &&
               commands->IsChecked(PlayWorldPlayInNewWindowCommand) &&
               !commands->IsChecked(PlayWorldPlayInViewportCommand) &&
               !(commands->IconOf(PlayWorldPlayCommand) == ui::icons::Play),
           "choosing New Editor Window becomes the play mode of the tool bar");
    const bool played = StepTryoutFrames(windows);
    ui::UiWindow* window = tryout.GameWindow().Window();
    const TryoutGameScreen* screen = tryout.Screen();
    if (expect(played && window != nullptr && window != &primary && screen != nullptr &&
                   screen->View() != nullptr &&
                   ui::Application::Find(*screen->View()) == &window->App(),
               "the game view is in its own window")) {
        expect(screen->View()->PixelSize() == tryout.GameWindow().RequestedSize(),
               "the game view of the new window has the size from the settings");
        expect(screen->MouseHint() == nullptr, "the new window has no mouse hint");
        expect(!commands->IsEnabled(PlayWorldPossessEjectCommand),
               "the player cannot be ejected from its own window");
        const bool ready = StepUntilTryoutViewReady(windows, tryout, scenes);
        ShellImage image(allocator);
        expect(ready && CaptureShellWindow(windows, *window, image) &&
                   WriteShellCapture(allocator, image, TryoutNewWindowFileName),
               "the Tryout window is captured");
        window->NativeWindow().RequestClose();
    }

    // 닫기 요청은 OS 메시지로 온다.
    bool stepped = true;
    const uint64 closeDeadline = platform::MonotonicNanoseconds() + TryoutCloseNanoseconds;
    while (stepped && tryout.HasSession() && platform::MonotonicNanoseconds() < closeDeadline) {
        stepped = StepTryoutFrame(windows);
    }

    stepped = stepped && StepTryoutFrames(windows);
    expect(stepped && !tryout.HasSession() && tryout.GameWindow().Window() == nullptr,
           "closing the Tryout window ends the session and removes the window");
    if (tryout.HasSession()) {
        tryout.RequestStop();
        (void)StepTryoutFrames(windows);
    }

    tryout.SetPlayMode(before);
}

// 플레이어 여럿이다(57.4절): 저마다 자기 창에 게임을 그리고, 창이 겹치지 않으며, 함께 멈추고, 한
// 창을 닫으면 모두 끝난다.
void CheckTryoutPlayers(Allocator& allocator, ui::UiWindowSet& windows, ShellTryout& tryout,
                        ShellSceneRendering& scenes, config::ConfigContext* settings,
                        const auto& expect) noexcept {
    const TryoutPlayMode before = tryout.PlayMode();
    const int32 playersBefore = tryout.NumberOfPlayers();
    const bool small = settings != nullptr &&
                       settings
                           ->AddAssignment(config::ConfigLayer::Console, TryoutSmallPlayersTag,
                                           TryoutPlayerWidthTarget, TryoutSmallPlayerWidth)
                           .IsOk() &&
                       settings
                           ->AddAssignment(config::ConfigLayer::Console, TryoutSmallPlayersTag,
                                           TryoutPlayerHeightTarget, TryoutSmallPlayerHeight)
                           .IsOk() &&
                       settings->Sync().IsOk();
    expect(small, "the Tryout players take a small window");
    TryoutPlayers& players = tryout.Players();
    tryout.SetNumberOfPlayers(TryoutSeveralPlayers);
    tryout.PlayIn(TryoutPlayMode::NewWindow);
    bool opened = StepTryoutFrames(windows) && players.Count() == TryoutSeveralPlayers;
    for (int32 index = 0; opened && index < players.Count(); ++index) {
        opened = players.At(index).IsRunning() && players.At(index).Window().IsOpen();
    }

    if (expect(opened, "each Tryout player runs in its own window")) {
        for (int32 index = 0; index < players.Count(); ++index) {
            TryoutPlayer& player = players.At(index);
            for (int32 other = 0; other < index; ++other) {
                expect(player.Session()->GetEngine() != players.At(other).Session()->GetEngine() &&
                           (player.Settings() == nullptr ||
                            player.Settings() != players.At(other).Settings()),
                       "the Tryout players share neither the engine nor the settings");
            }

            const bool ready = StepUntilTryoutViewReady(windows, player, scenes);
            ShellImage image(allocator);
            expect(ready && player.Window().IsShown() &&
                       CaptureShellWindow(windows, *player.Window().Window(), image) &&
                       WriteShellCapture(allocator, image, TryoutPlayerFileNames[index]),
                   "the window of each Tryout player is captured");
        }

        const EditorWorldView& view = tryout.PanelWorld();
        bool listed = view.PlayerCount() == TryoutSeveralPlayers;
        for (int32 index = 0; listed && index < players.Count(); ++index) {
            listed = view.TryoutSourceAt(static_cast<usize>(index)).IsOpen();
        }

        expect(listed, "the panels can show the world of each Tryout player");
        const Optional<TryoutWindowPlacement> second = players.At(1).Window().RequestedPlacement();
        const Optional<TryoutWindowPlacement> third = players.At(2).Window().RequestedPlacement();
        const auto apart = [](const TryoutWindowPlacement& a,
                              const TryoutWindowPlacement& b) noexcept {
            return a.position.x + a.size.x <= b.position.x ||
                   b.position.x + b.size.x <= a.position.x ||
                   a.position.y + a.size.y <= b.position.y ||
                   b.position.y + b.size.y <= a.position.y;
        };
        expect(second && third && apart(*second, *third),
               "the windows of the Tryout players do not overlap");

        tryout.Pause();
        bool paused = tryout.IsPaused();
        for (int32 index = 0; index < players.Count(); ++index) {
            paused = paused && players.At(index).IsPaused();
        }

        tryout.Resume();
        expect(paused && !tryout.IsPaused(), "Pause and Resume reach every Tryout player");
        if (players.At(1).Window().IsOpen()) {
            players.At(1).Window().Window()->NativeWindow().RequestClose();
        }
    }

    bool stepped = true;
    const uint64 deadline = platform::MonotonicNanoseconds() + TryoutCloseNanoseconds;
    while (stepped && tryout.HasSession() && platform::MonotonicNanoseconds() < deadline) {
        stepped = StepTryoutFrame(windows);
    }

    stepped = stepped && StepTryoutFrames(windows);
    bool removed = true;
    for (int32 index = 0; index < players.Count(); ++index) {
        removed = removed && players.At(index).Window().Window() == nullptr;
    }

    expect(stepped && !tryout.HasSession() && removed,
           "closing one Tryout window ends every player and removes the windows");
    if (tryout.HasSession()) {
        tryout.RequestStop();
        (void)StepTryoutFrames(windows);
    }

    expect(!small || (settings->Unset(config::ConfigLayer::Console, TryoutSmallPlayersTag).IsOk() &&
                      settings->Sync().IsOk()),
           "the Tryout players get their window size back");
    tryout.SetNumberOfPlayers(playersBefore);
    tryout.SetPlayMode(before);
}

} // namespace

bool RunTryoutSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                       ShellAssets& assets, ShellLevels& levels, ShellTryout& tryout,
                       ShellExtensions& extensions, config::ConfigContext* settings,
                       const TryoutDirectorPick& pickDirector) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorFramework, "Shell self-test check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };
    const SharedPtr<const ui::CommandList> commands = tryout.CommandList();
    if (!expect(commands.Get() != nullptr, "the Tryout commands exist")) {
        return false;
    }

    // 사용자 설정에 새 창이 남아 있어도 레벨 viewport에서 검사한다(이 실행의 메모리 값만 바뀐다).
    tryout.SetPlayMode(TryoutPlayMode::SelectedViewport);

    // 레벨이 없으면 둘 다 꺼져 있고 Esc·Pause 키는 처리되지 않는다(초점 경로·다른 명령이 받는다).
    expect(!tryout.CanPlay() && !tryout.CanStop() && tryout.Session() == nullptr,
           "Play and Stop are disabled without a level");
    ui::Application& app = primary.App();
    expect(!PressTryoutKey(app, PlayWorldStopChord.key, false),
           "Escape passes through when no Tryout session runs");
    expect(!PressTryoutKey(app, PlayWorldTogglePauseChord.key, false),
           "the Pause key passes through when no Tryout session runs");

    tryout.SetFixedFrameDelta(TryoutSelfTestFrameSeconds);
    EditorLevelSession& level = levels.Session();
    AssetOperationReport report(allocator);
    AssetDiagnostic failure;
    if (!expect(assets.Session().CreateLevel(TryoutSelfTestLevelPath, report).IsOk(),
                "the Tryout self-test level is created") ||
        !expect(level.Open(report.id, &failure).IsOk() && level.Document() != nullptr,
                "the Tryout self-test level opens")) {
        return false;
    }

    uint64 requestId = 0;
    bool spawned = true;
    for (uint32 index = 0; index < TryoutSelfTestActors; ++index) {
        spawned = spawned && SpawnTryoutActor(level, requestId);
    }

    expect(spawned, "the Tryout self-test actors are spawned");
    // Sparks 콤보로 World override Director를 고른다(41장 41.6절 1 — 빈 TypeId면 건너뜀).
    const TypeId director = pickDirector.IsBound() ? pickDirector.Execute() : TypeId{};

    TryoutNotices notices;
    ShellExtensionToken noticesToken;
    if (auto registered = notices.Register(extensions);
        expect(registered.IsOk(), "the Tryout self-test extension registers")) {
        noticesToken = Move(registered.Value());
    }

    // Play(Alt+P)는 표시만 하고 다음 셸 프레임이 시작한다(STD179).
    expect(tryout.CanPlay() && PressTryoutKey(app, PlayWorldPlayChord.key, true) &&
               tryout.Session() == nullptr && !tryout.CanPlay(),
           "Alt+P requests Play and the session starts on the next frame");
    const bool played = StepTryoutFrames(windows);
    TryoutSession* session = tryout.Session();
    expect(played && session != nullptr && session->State() == TryoutState::Running &&
               session->GetEngine() != nullptr && session->Frames() > 0,
           "the Tryout session runs after Play");
    // 편집 World와 Tryout World가 셸 태그 사전 하나(같은 번호)를 쓴다(40.12절 SN1b).
    const World* editWorld = level.GetWorld();
    Engine* tryoutEngine = session != nullptr ? session->GetEngine() : nullptr;
    const World* tryoutWorld = tryoutEngine != nullptr && tryoutEngine->WorldCount() > 0
                                   ? tryoutEngine->WorldAt(0)
                                   : nullptr;
    expect(editWorld != nullptr && tryoutWorld != nullptr && editWorld->Tags() != nullptr &&
               tryoutWorld->Tags() == editWorld->Tags() &&
               &tryoutEngine->Tags() == editWorld->Tags(),
           "the editor World and the Tryout World share the shell tag dictionary");
    expect(session != nullptr && session->Adoption().adopted.actors ==
                                     TryoutSelfTestActors + TryoutSelfTestLevelActors,
           "the Tryout world adopted the level actors");
    expect(!tryout.CanPlay() && tryout.CanStop() && tryout.IsTryoutInProgress(),
           "Stop is enabled and Play is disabled in Tryout");
    // 레벨을 바꾸는 New Level·Open Level은 Tryout 중 꺼진다(38장 세부 4).
    expect(levels.IsTryoutRunning() && !levels.CanNewLevel() && !levels.CanOpenLevelDialog(),
           "New Level and Open Level are disabled during Tryout");
    if (session != nullptr) {
        if (director != TypeId{}) {
            CheckTryoutDirector(*session, director, expect);
        }

        CheckTryoutSettings(allocator, tryout, *session, settings, expect);
        CheckTryoutExtensions(extensions, *session->GetEngine(), expect);
        CheckTryoutPause(windows, app, *commands, tryout, expect);
        CheckTryoutScriptStop(*commands, tryout, expect);
    }

    // Stop(Esc)도 표시만 하고 다음 프레임이 끝낸다.
    expect(PressTryoutKey(app, PlayWorldStopChord.key, false), "Escape stops the Tryout session");
    const bool stopped = StepTryoutFrames(windows);
    expect(stopped && tryout.Session() == nullptr && tryout.CanPlay() && !tryout.CanStop() &&
               !tryout.IsTryoutInProgress(),
           "the Tryout session ends after Stop and Play is enabled again");
    expect(notices.Ended(1), "a Tryout extension hears the start and the end of a session once");
    // 고른 것은 undo 하나로 되돌아간다(Transaction "Set Override Director Class" 하나).
    if (director != TypeId{}) {
        UndoTryoutDirector(level, expect);
    }

    CheckTryoutEndings(allocator, windows, primary, tryout, extensions, notices, noticesToken,
                       expect);

    // 레벨을 닫으면 세션이 끝난다(35.5절 6).
    if (auto registered = notices.Register(extensions);
        expect(registered.IsOk(), "the Tryout self-test extension registers again")) {
        noticesToken = Move(registered.Value());
    }

    tryout.RequestPlay();
    const bool replayed = StepTryoutFrames(windows);
    expect(replayed && tryout.Session() != nullptr && tryout.CanStop(),
           "Play starts a second Tryout session");
    expect(level.Close(true).IsOk(), "the Tryout self-test level closes");
    const bool closed = StepTryoutFrames(windows);
    expect(closed && tryout.Session() == nullptr && !tryout.CanPlay() && !tryout.CanStop(),
           "closing the level ends the Tryout session");
    expect(notices.Ended(5), "the extension hears once that the level closed");
    tryout.SetFixedFrameDelta(0.0);
    return passed;
}

bool RunTryoutViewSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                           ShellTryout& tryout, ShellSceneRendering& scenes,
                           config::ConfigContext* settings, World& level, AssetId box,
                           const Delegate<bool()>& checkEjected) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorFramework, "Shell Tryout view check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };

    TryoutScene scene;
    if (!expect(!box.IsNull() && PlaceTryoutScene(allocator, level, box, scene),
                "the scene of the Tryout game view is placed")) {
        (void)RemoveTryoutScene(level, scene);
        return false;
    }

    const bool drawn = StepTryoutFrames(windows);
    ui::UiTextureId target{};
    tryout.SetFixedFrameDelta(TryoutSelfTestFrameSeconds);
    tryout.RequestPlay();
    const bool played = StepTryoutFrames(windows);
    const TryoutGameScreen* screen = tryout.Screen();
    World* world = TryoutGameWorld(tryout);
    if (expect(drawn && played && screen != nullptr && screen->View() != nullptr &&
                   ui::Application::Find(*screen->View()) != nullptr && world != nullptr,
               "Play shows the game view in the level viewport")) {
        expect(screen->HasCamera() && scenes.Views().ViewCount(*world) == 1,
               "the game view follows the player camera of the Tryout world");
        CheckTryoutStart(allocator, windows, primary, tryout, expect);
        if (expect(StepUntilTryoutViewReady(windows, tryout, scenes),
                   "the game view shows its loaded scene")) {
            bool settled = true;
            for (uint32 frame = 0; frame < TryoutViewSettleFrames; ++frame) {
                settled = settled && StepTryoutFrame(windows);
            }

            // 프레임을 도는 동안 세션이 바뀌었을 수 있어 화면을 다시 찾는다.
            screen = tryout.Screen();
            target = screen != nullptr && screen->View() != nullptr ? screen->View()->Texture()
                                                                    : ui::UiTextureId{};
            Array<uint8> rgba(allocator);
            expect(settled && screen != nullptr && screen->View() != nullptr &&
                       scenes.CaptureRenderTarget(screen->View()->Texture(), rgba).IsOk() &&
                       IsMostlyLit(rgba),
                   "the game view is not black");
            ShellImage image(allocator);
            expect(CaptureShellWindow(windows, primary, image) &&
                       WriteShellCapture(allocator, image, TryoutViewFileName),
                   "the window with the game view is captured");
            CheckTryoutGameUi(allocator, windows, primary, tryout, expect);
            CheckTryoutPanels(allocator, windows, primary, tryout, expect);
            CheckTryoutEject(allocator, windows, primary, tryout, scenes, expect);
        }
    }

    tryout.RequestStop();
    const bool stopped = StepTryoutFrames(windows);
    // 썸네일이 자기 타깃을 만들고 놓을 수 있어 수가 아니라 게임 화면의 타깃만 본다.
    bool released = true;
    for (const ui::UiTextureId live : scenes.RenderTargets()) {
        released = released && !(live == target);
    }

    expect(stopped && tryout.Session() == nullptr && tryout.Screen() == nullptr && released,
           "Stop removes the game view and its render target");
    expect(!tryout.PanelWorld().ShowsTryout(),
           "the editor panels return to the edited level after Stop");
    CheckTryoutSimulate(allocator, windows, primary, tryout, scenes, checkEjected, expect);
    CheckTryoutNewWindow(allocator, windows, primary, tryout, scenes, expect);
    CheckTryoutPlayers(allocator, windows, tryout, scenes, settings, expect);
    expect(RemoveTryoutScene(level, scene), "the scene of the Tryout game view is removed");
    tryout.SetFixedFrameDelta(0.0);
    return passed;
}

} // namespace rocks::editor
