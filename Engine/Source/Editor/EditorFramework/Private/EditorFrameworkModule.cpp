#include "EditorFrameworkModule.h"

#include "Home/HomeShell.h"
#include "Home/HomeView.h"
#include "Projects/CreatedProjectPaths.h"
#include "Projects/RecentProjects.h"
#include "Rendering/EditorHdrOutput.h"
#include "Rendering/EditorLaneProcessor.h"
#include "Rendering/ShellDevice.h"
#include "Rendering/ShellRenderLane.h"
#include "Rendering/ShellSceneConnection.h"
#include "Shell/ProjectRebuildWindow.h"
#include "Shell/ProjectsWindow.h"
#include "Shell/ShellAssetEditing.h"
#include "Rendering/ShellPreviewWorlds.h"
#include "Shell/ShellAssetEditors.h"
#include "Shell/ShellAssetKinds.h"
#include "Shell/ShellAssetRefresh.h"
#include "Shell/ShellAssetSource.h"
#include "Shell/ShellAssets.h"
#include "Shell/AutosaveRestoreWindow.h"
#include "Shell/ShellAutosave.h"
#include "Shell/ShellBoot.h"
#include "Shell/ShellCommandletRun.h"
#include "Shell/ShellPluginIcons.h"
#include "Shell/ShellPlugins.h"
#include "Shell/ShellContent.h"
#include "Shell/ShellExit.h"
#include "Shell/ShellSettingsSync.h"
#include "Shell/ShellFileNotices.h"
#include "Shell/ShellDrawers.h"
#include "Shell/ShellEditRefusalNotice.h"
#include "Shell/ShellElementTree.h"
#include "Shell/ShellMessageLog.h"
#include "Shell/ShellExitPrompts.h"
#include "Shell/ShellAboutWindow.h"
#include "Shell/ShellKeyboardShortcuts.h"
#include "Shell/ShellLayout.h"
#include "Shell/ShellLevels.h"
#include "Shell/ShellMissingObjects.h"
#include "Shell/ShellMissingPlugins.h"
#include "Shell/ShellLightBake.h"
#include "Shell/ShellLightingMenu.h"
#include "Shell/ShellLightingPreferences.h"
#include "Shell/ShellOutputLogPreferences.h"
#include "Shell/ShellLightingResults.h"
#include "Shell/ShellLightingSettingsNotice.h"
#include "Shell/ShellLightingValidity.h"
#include "Shell/ShellLightingViewFeed.h"
#include "Shell/ShellNavigationBuild.h"
#include "Shell/ShellNavigationMenu.h"
#include "Shell/ShellNavigationPreferences.h"
#include "Shell/ShellMajorTabs.h"
#include "Shell/ShellMenuBar.h"
#include "Shell/ShellMenus.h"
#include "Shell/ShellOuterSubsystems.h"
#include "Shell/ShellCaptureRequests.h"
#include "Shell/ShellOutputFolder.h"
#include "Shell/ShellSparksEditScripts.h"
#include "Shell/ShellPanelWindows.h"
#include "Shell/ShellSideDrawer.h"
#include "Shell/ShellPreviewText.h"
#include "Shell/ShellProgress.h"
#include "Shell/ShellProjectScreenshot.h"
#include "Shell/ShellProjectSwitch.h"
#include "Shell/ShellRelaunch.h"
#include "Shell/ShellSelfTest.h"
#include "Shell/ShellSelfTestHome.h"
#include "Shell/ShellSelfTestLighting.h"
#include "Shell/ShellSelfTestNavigation.h"
#include "Shell/ShellFolderSaving.h"
#include "Shell/ShellPackageReclaim.h"
#include "Shell/ShellMissingReferences.h"
#include "Shell/ShellSaveContent.h"
#include "Shell/ShellSelfTestPlan.h"
#include "Shell/ShellSelfTestProject.h"
#include "Shell/ShellSparksDebug.h"
#include "Shell/ShellSparksDictionary.h"
#include "Shell/ShellSparksCommands.h"
#include "Shell/ShellSparksMessageLog.h"
#include "Shell/ShellSparksProject.h"
#include "Shell/ShellSparksRetire.h"
#include "Shell/ShellSparksSave.h"
#include "Shell/ShellStatusBarToolBar.h"
#include "Shell/ShellStartupLevel.h"
#include "Shell/ShellTags.h"
#include "Shell/ShellToolBar.h"
#include "Shell/ShellTranslationNotices.h"
#include "Shell/ShellTextPicker.h"
#include "Shell/ShellTryout.h"
#include "Shell/ShellUnbuiltLighting.h"
#include "Shell/ShellUnsavedEdits.h"
#include "Shell/ShellUnsavedEditsView.h"
#include "Shell/ShellUnsavedWork.h"
#include "Thumbnails/ShellThumbnails.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Menus/LevelEditorMenuContext.h>
#include <EditorFramework/MessageLog/MessageLogRegistry.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorFramework/Rendering/ShellTexturePreview.h>
#include <EditorFramework/Shell/LevelViewportKeys.h>
#include <EditorFramework/Shell/TryoutViewports.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellHostProfile.h>
#include <EditorFramework/Shell/StartupProject.h>
#include <EditorFramework/Style/StrataStyle.h>

#include <ConsoleUi/ConsoleSession.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Module/ModuleEntry.h>
#include <Core/ScopeExit.h>
#include <Core/Text/Path.h>
#include <AssetRuntime/AssetPrepareService.h>
#include <AssetRuntime/CookedManifest.h>
#include <Config/ConfigContext.h>
#include <Core/Time/DateTime.h>
#include <EditorBackend/Documents/EditorStartupSettings.generated.h>
#include <EditorBackend/Documents/SideDrawerSettings.generated.h>
#include <EditorBackend/Diagnostics/OutputLogSettings.generated.h>
#include <EditorBackend/Lighting/LightingBuildUserSettings.generated.h>
#include <EditorBackend/Lighting/LightingBuildUserSettings.h>
#include <EditorBackend/Navigation/NavigationBuildUserSettings.generated.h>
#include <EditorBackend/Navigation/NavigationBuildUserSettings.h>
#include <EditorBackend/ProjectBuild/PlatformProjectBuildProcess.h>
#include <EditorBackend/ProjectBuild/SdkBuildTool.h>
#include <EditorBackend/Documents/EditorStartupSettings.h>
#include <EditorBackend/Documents/SideDrawerSettings.h>
#include <EditorBackend/Documents/LoadingSavingSettings.generated.h>
#include <EditorBackend/Documents/LoadingSavingSettings.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.generated.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.h>
#include <EditorBackend/SourceCode/SourceCodeAccessSettings.generated.h>
#include <EditorBackend/SourceCode/SourceCodeAccessSettings.h>
#include <EditorBackend/WorldEditing/EditorWorldAssetNotices.h>
#include <EditorFramework/SourceCode/SourceCodeAccess.h>
#include <ScriptLevelHooks/ScriptAssetIndexLookup.h>
#include <SourceCodeAccess/SourceCodeLauncher.h>
#include <Graphics/GraphicsBackendRegistry.h>
#include <HostConfig/HostSettings.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Platform/Clock.h>
#include <Core/FileError.h>
#include <Platform/File.h>
#include <PlatformWindow/Window.h>
#include <Projects/ProjectPluginSet.h>
#include <RenderBase/ProjectShaderSettings.h>
#include <RenderBase/RenderLane.h>
#include <Renderer/RendererSystemSettings.h>
#include <TextCatalog/TextService.h>
#include <TextLayoutBackend/TextLayoutBackend.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockWindowController.h>
#include <ToolFontSet/ToolFontSet.h>
#include <UiCore/StyleRegistry.h>
#include <UiRender/LaneUiRenderer.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Rendering/EngineUiImages.h>
#include <UiWindowHost/Rendering/WindowRasterImages.h>
#include <Localization/Loc.h>
#include <UiFramework/Application/InputPreview.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiWindowHost/Text/FontText.h>
#include <UiWindowHost/Text/FontTextShaper.h>
#include <UiWindowHost/Services/UiAccessibilitySettings.h>
#include <UiWindowHost/Text/UiFontSettings.h>
#include <UiWindowHost/Window/UiWindowSet.h>
#include <World/WorldSubsystemCatalog.h>

namespace rocks::editor {

namespace {

// 사용자 단축키 파일 폴더다(UserDataDirectory 아래 — 배치 파일과 같은 사용자 층, 26장 STD87).
constexpr StringView KeyBindingsDirectory = "/RocksStrata/Config";

// 주 창 제목이다. 제품 이름이라 번역하지 않는다.
constexpr TextLiteral ShellTitle = Invariant("Rocks Strata");
// 사람 실행 주 창의 복원 크기(논리 픽셀)다. 창은 처음 최대화로 연다(20장 STD279 — UE
// FRootWindowLocation 기본 WindowSize 1280×720·InitiallyMaximized 참).
constexpr uint32 ShellWidth = 1280;
constexpr uint32 ShellHeight = 720;
// 사람 없는 실행(self-test·snapshot)의 숨긴 주 창 크기다. 배치·캡처 검사가 모니터와 무관한
// 크기를 보게 고정한다.
constexpr uint32 ShellHeadlessWidth = 1600;
constexpr uint32 ShellHeadlessHeight = 900;
// 단조 시계 ns를 초로 바꾸는 배율이다(편집 World 프레임 시간 — 37.18절 STD278).
constexpr double NanosecondsToSeconds = 1.0e-9;

// 사용자 단축키 파일을 켠다(26장 STD87 — UserDataDirectory/RocksStrata/Config). 뿌리를 얻지
// 못하면 Warning 뒤 파일 없이 간다(바꾼 단축키가 남지 않는다).
void EnableKeyBindingsFile(Allocator& allocator, EditorCommands& commands) noexcept {
    String directory(allocator);
    auto found = UserDataDirectory(directory);
    if (found) {
        found = directory.TryAppend(KeyBindingsDirectory);
    }

    if (!found) {
        Log::Warning(LogEditorFramework,
                     "The user data folder is unknown ({Error}); key binding changes are not saved",
                     ErrorCodeName(found.Error()));
        return;
    }

    if (auto enabled = commands.EnableFile(directory.View()); !enabled) {
        Log::Warning(LogEditorFramework,
                     "The key bindings file could not be enabled ({Error}); key binding changes "
                     "are not saved",
                     ErrorCodeName(enabled.Error()));
    }
}

// 주 창을 만들고 셸 루프를 돈다(렌더러·글꼴이 살아 있는 범위 — 16.3절).
int32 RunWindows(const EditorShellArgs& args, ui::UiRenderer& renderer, ui::FontText& font,
                 ShellSceneRendering& scenes, ShellTexturePreview& textures,
                 ShellExtensions& extensions, AssetKindRegistry& kinds, MenuRegistry& menus,
                 EditorCommands& commands, const ShellCommandSets& shellCommands,
                 EditorNotifications& notifications, EditorWorldServices& worldServices,
                 ShellSelfTestPlan* selfTestPlan) noexcept {
    Allocator& allocator = *args.allocator;
    auto styles = MakeShellStyles(allocator);
    if (!styles) {
        Log::Error(LogEditorFramework, "The shell styles could not be registered ({Error})",
                   ErrorCodeName(styles.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    const ShellResources resources{.styles = *styles.Value().registry,
                                   .strata = *styles.Value().strata};
    ui::VectorImageAtlas icons(allocator, renderer);
    // 창 테두리·독·도구 부품이 엔진 공용 그림을 쓴다.
    if (auto registered = ui::RegisterEngineUiImages(icons); !registered) {
        Log::Error(LogEditorFramework, "Engine UI images could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    // 에디터 그림(Asset Browser 형식 아이콘 등 — 22.5절 ST8a4 6)이다. 실패는 Warning(아이콘 없이
    // 연다 — RegisterEngineImageDirectory가 원인을 남긴다).
    (void)ui::RegisterEngineImageDirectory(icons, EditorIconDirectory);

    // 창 아이콘(Rocks 로고)과 스포이드 커서 그림이다(UI 툴킷 19.6·25.2절). 읽지 못하면 원인을
    // 남기고 OS 기본 아이콘·Crosshair로 연다.
    ui::WindowRasterImages windowIcons(allocator, ui::WindowIconPath, ui::WindowIconSizes);
    if (auto loaded = windowIcons.Load(); !loaded) {
        Log::Warning(LogEditorFramework,
                     "The window icon could not be loaded ({Error}); using the default icon",
                     ErrorCodeName(loaded.Error()));
    }

    ui::WindowRasterImages eyeDropperCursor(allocator, ui::EyeDropperCursorPath,
                                            ui::EyeDropperCursorSizes);
    if (auto loaded = eyeDropperCursor.Load(); !loaded) {
        Log::Warning(LogEditorFramework,
                     "The EyeDropper cursor could not be loaded ({Error}); using the Crosshair "
                     "cursor",
                     ErrorCodeName(loaded.Error()));
    }

    // 셸 에셋 재료다(22.4절 2): 패널 내용이 세션·알림을 날 포인터로 쥐므로 독
    // 영역(content)·등록부·창 집합보다 먼저 만들어 나중에 부순다. 사람 없는 실행은 사용자
    // 프로젝트를 찾지 않는다: 스냅샷은 엔진 전용(화면 기준선), self-test는 준 프로젝트 또는 새로
    // 만든 self-test 프로젝트다(23장 STD58 — 그때만 임포트 검사가 콘텐츠를 바꾼다).
    const bool headless = args.selfTest || args.snapshot;
    StringView projectDirectory = args.projectDirectory;
    bool scratchProject = false;
    if (args.snapshot && !projectDirectory.IsEmpty()) {
        Log::Info(LogEditorFramework, "The project argument is ignored by --snapshot: {Path}",
                  projectDirectory);
        projectDirectory = {};
    } else if (args.selfTest && !projectDirectory.IsEmpty()) {
        Log::Info(LogEditorFramework,
                  "The self-test runs on the given project and skips the checks that change "
                  "content: {Path}",
                  projectDirectory);
    } else if (args.selfTest) {
        if (!PrepareSelfTestProject(allocator)) {
            return ExitCode(ShellExit::ProjectOpenFailed);
        }

        projectDirectory = SelfTestProjectFolder();
        scratchProject = true;
    }

    // 셸 이름 pool은 호스트 설정 pool 하나다(40.12절 SN1a — 에셋·편집 World·Tryout이 나눈다).
    ShellAssets assets(allocator, *args.modules,
                       args.settings != nullptr ? args.settings->Names() : nullptr);
    if (auto opened = assets.Open(projectDirectory, args.settings); !opened) {
        return ExitCode(ShellExit::ProjectOpenFailed);
    }

    // 기술자가 깨졌으면 에셋을 열 때 이미 거절됐다.
    ShellPlugins shellPlugins;
    if (auto opened = shellPlugins.Open(assets.Session().Layout(), args.modules->Services());
        !opened) {
        return ExitCode(ShellExit::ProjectOpenFailed);
    }

    const ProjectPluginSet& plugins = shellPlugins.Set();
    assets.Session().SetPlugins(plugins, *args.modules);
    (void)RegisterPluginIcons(icons, platform::PhysicalFileSystem(), plugins);

    // 에디터 에셋 소스다(39.3절 4 ES4a): 에셋 재료 바로 뒤, 레벨 재료(편집 World)·Tryout보다 먼저
    // 만들어 그 둘보다 나중에 부순다. 시작은 셸 알림 서비스가 붙은 뒤다(실패 알림이 보이게).
    ShellAssetSource assetSource(allocator, *args.modules, assets.Session(), assets.Types(),
                                 assets.Names(), notifications);

    // 구운 조명 유효성 판정이다(Docs/Design/Ignis 14.9.10절): 편집 World·Tryout보다 나중에, 에셋
    // 세션보다 먼저 부순다. 에셋 소스가 시작하지 못해도 건다.
    ShellHostProfile hostProfile(allocator, *args.modules, assets.Types(), assets.Session());
    ShellLightingValidity lightingValidity(allocator);
    lightingValidity.Start(assets.Session(), &hostProfile);

    // 셸 태그 사전 하나다(40.12절 SN1b): 모든 편집 World와 Tryout Engine이 빌리므로 레벨 재료보다
    // 먼저 만들어 나중에 부순다. 실패는 원인 Error 뒤 사전 없이 계속하고, 알림은 알림 목록이 창에
    // 붙은 뒤 띄운다.
    ShellTags shellTags(allocator);
    (void)shellTags.Start(assets.Session().Layout(), plugins);

    // 패널 글자 셰이퍼다(셸 글꼴 — Output Log·확장 패널이 함께 쓴다).
    auto shaper = SharedPtr<ui::FontTextShaper>::TryMake(allocator, allocator, font);
    if (!shaper) {
        Log::Error(LogEditorFramework, "The panel text shaper could not be made ({Error})",
                   ErrorCodeName(shaper.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    // 글자 레이블 factory다(창 제목·메뉴·탭·상태 표시줄·패널이 같은 패널 셰이퍼로 묶는다).
    const SharedPtr<ui::TextShaper> labelShaper = shaper.Value();
    const PanelLabelFactory makeLabel = MakeLabelFactory(allocator, labelShaper);
    // 셸 레벨 재료다(24.5절 세부 9): 패널이 레벨 세션을 빌리고(패널 내용은 독 영역이 쥔다 — 독
    // 영역보다 오래 산다) 메뉴·창 제목·닫기 guard가 쓰므로 독 영역·등록부·창 집합보다 먼저 만들어
    // 나중에 부순다. 에셋 재료보다는 먼저 부서진다(세션 closer).
    // 편집 World는 모듈 subsystem catalog와 셸 설정 문맥, 셸 바깥 subsystem 테이블의 창으로
    // 연다(40장 STD219·STD221·40.10절 — 엔진 묶음은 Main이 셸 앞에서 세웠다). 테이블은 레벨
    // 재료보다 먼저 만들어 나중에 부순다(넣는 쪽 — Render 장면 연결·Sparks 편집 session — 은 첫
    // 레벨 열기 전에 넣는다). 편집 World의 Sparks session 소유자는 테이블 뒤·레벨 재료 앞에 만들어
    // 편집 World 끝 hook을 받는다 (40.10절 5, ScriptRuntime 38-EI6f3b.ko.md 32.128절 b-D1 — 레벨
    // 세션보다 오래 산다). 레벨 재료가 부서지기 전에 종료 중으로 둔다(마지막 레벨 끝 hook에서 다시
    // 세우지 않는다).
    ShellOuterSubsystems outerSubsystems(allocator);
    // 셸 viewport 장면 재료다(37장 37.13절 1): 바깥 테이블 바로 뒤·레벨 재료 앞에 만들어 편집
    // World보다 나중에, 표보다 먼저 부순다(연결 World가 먼저 빠진다). 시작은 소스 Start 바로 뒤다.
    ShellSceneConnection sceneConnection(allocator, *args.modules, assets.Types(), assets.Names(),
                                         scenes, outerSubsystems, &font);
    // 편집 World Sparks의 에셋 리터럴·필드 값은 저작 색인이 답한다(ScriptRuntime 51장 ea-D5). 편집
    // session보다 나중에 부순다.
    const ScriptAssetIndexLookup sparksAssetLookup(allocator, assets.Session().Service().Index());
    ShellSparksEditScripts sparksEditScripts(allocator, outerSubsystems, notifications);
    ShellLevels levels(allocator, assets, shaper.Value(),
                       args.modules->Services().Find<WorldSubsystemCatalog>(), args.settings,
                       outerSubsystems.Lookup(), sparksEditScripts.WorldEndHook(), &worldServices,
                       shellTags.Dictionary());
    // 에셋 편집기의 미리보기 World를 만든다(48장 48.4절 2). 장면 연결 뒤에 만들어 먼저 부순다. 에셋
    // 편집기 창(미리보기 World)은 이보다 먼저 닫힌다.
    ShellPreviewWorlds previewWorlds(
        allocator, {.types = &assets.Types(),
                    .scenes = &scenes,
                    .outer = &outerSubsystems,
                    .names = &assets.Names(),
                    .tags = shellTags.Dictionary(),
                    .subsystemCatalog = args.modules->Services().Find<WorldSubsystemCatalog>(),
                    .settings = args.settings});
    ROCKS_ON_SCOPE_EXIT {
        sparksEditScripts.BeginShutdown();
    };
    if (auto initialized = levels.Initialize(shellCommands.Generic(), shellCommands.MainFrame(),
                                             commands.Bindings());
        !initialized) {
        Log::Error(LogEditorFramework, "The shell level commands could not be made ({Error})",
                   ErrorCodeName(initialized.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    if (auto registered = levels.RegisterKind(kinds); !registered) {
        Log::Error(LogEditorFramework, "The level asset kind could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    // 셸 Tryout 재료다(35.13절 2 — 레벨 세션을 관찰하므로 레벨 재료 뒤에 만들어 먼저 부순다).
    // 소멸이 세션을 끝내고 엔진 묶음을 놓는다(창 집합보다 나중에 부서진다).
    // Tryout이 돌릴 Sparks 프로그램은 연 프로젝트의 Editor 타깃 출력이다(ScriptRuntime 35장 32.93절
    // f-D1). self-test가 새로 만든 프로젝트는 인자로 받은 프로젝트의 것을 쓴다(없으면 스크립트
    // 없음). 엔진 전용은 재료가 없다.
    ShellTryoutScripts tryoutScripts;
    if (scratchProject && !args.selfTestScripts.IsEmpty()) {
        const auto directory = Path::Directory(args.selfTestScripts);
        const auto name = Path::BaseFileName(args.selfTestScripts);
        if (!directory || !name || name.Value().IsEmpty()) {
            Log::Error(LogEditorFramework,
                       "--self-test-scripts needs the path of a .rocksproject file: {Path}",
                       args.selfTestScripts);
            return ExitCode(ShellExit::InvalidArguments);
        }

        // 폴더 없이 파일 이름만 주면 지금 폴더의 프로젝트다.
        tryoutScripts = {.projectDirectory =
                             directory.Value().IsEmpty() ? StringView(".") : directory.Value(),
                         .projectName = name.Value(),
                         .configuration = args.buildConfiguration};
    } else if (!scratchProject && !projectDirectory.IsEmpty()) {
        tryoutScripts = {.projectDirectory = projectDirectory,
                         .projectName = args.projectName,
                         .configuration = args.buildConfiguration};
    }

    // 게임 화면을 끼울 자리다(53.2절 STD380 — 패널과 Tryout이 함께 쓰므로 둘보다 먼저 만든다).
    TryoutViewports tryoutViewports(allocator);

    // Sparks 디버거 채널이다(SparksDebugger 5.3절 — Tryout 세션이 묶이므로 먼저 만들어 나중에
    // 부순다). 사람 없는 실행은 열지 않는다.
    ShellSparksDebug sparksDebug(allocator, notifications, args.settings);
    if (!headless && !tryoutScripts.projectDirectory.IsEmpty()) {
        sparksDebug.Open(tryoutScripts.projectName);
    }

    ShellTryout tryout(allocator, *args.modules, levels, notifications, args.settings,
                       assets.Session().Layout(), plugins, &assetSource,
                       {args.bootTryoutSettings, args.bootTryoutState}, extensions, tryoutScripts,
                       args.previewTextService);
    tryout.SetScreen(&scenes, &tryoutViewports);
    // 게임 글자의 셰이퍼는 장면 연결이 준다(53.5a절). 연결이 서지 못하면 셸의 셰이퍼로 그린다.
    tryout.SetGameUi({.renderer = &renderer, .vectorImages = &icons, .shaper = labelShaper},
                     &sceneConnection);
    if (auto named =
            tryout.SetWindowNames(args.projectName, graphics::BackendName(args.graphicsBackend));
        !named) {
        return ExitCode(ShellExit::WindowFailed);
    }

    // 사람 없는 실행은 사용자 설정 파일을 쓰지 않는다(STD36).
    if (!headless && args.settings != nullptr) {
        tryout.AttachPreferences(*args.settings, platform::PhysicalFileSystem());
    }

    // 기능 모듈이 도는 세션에 닿는 길이다. 확장을 놓으면 이것으로 세션을 먼저 끝낸다.
    extensions.AttachTryout(&tryout);
    ROCKS_ON_SCOPE_EXIT {
        extensions.AttachTryout(nullptr);
    };
    tryout.SetSparksDebug(&sparksDebug);
    if (auto initialized = tryout.Initialize(shellCommands.PlayWorld(), commands.Bindings());
        !initialized) {
        Log::Error(LogEditorFramework, "The Tryout commands could not be made ({Error})",
                   ErrorCodeName(initialized.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    // 레벨에서 고칠 수 없는 것을 고치려 하면 까닭을 알린다. 듣지 못해도 거부는 그대로다.
    ShellEditRefusalNotice refusals(allocator, levels.Session(), notifications);
    if (auto started = refusals.Start(); !started) {
        Log::Warning(LogEditorFramework, "Refused edits will not show a notification ({Error})",
                     ErrorCodeName(started.Error()));
    }

    // 조명 굽기와 그 결과·설정이다(Docs/Design/Ignis 14.16.7절). 레벨·Tryout을 빌리므로 그 뒤에,
    // 가리키는 나가기 물음·패널·메뉴·창 집합보다 먼저 만든다. 굽는 중에 셸이 끝나면 소멸이 굽기를
    // 멈춘다. 사람 없는 실행은 사용자 설정 파일을 쓰지 않는다(STD36).
    ShellLightingPreferences lightingPreferences(
        args.settings, headless ? nullptr : &platform::PhysicalFileSystem());
    ShellLightingResults lightingResults(allocator, levels.Session(), assets.Session(), kinds);
    ShellLightBake lightBake(allocator, {.hostProfile = &hostProfile,
                                         .assets = &assets.Session(),
                                         .levels = &levels.Session(),
                                         .tryout = &tryout,
                                         .preferences = &lightingPreferences,
                                         .results = &lightingResults,
                                         .notifications = &notifications,
                                         .extensions = &extensions,
                                         .settings = args.settings});
    ShellUnbuiltLighting unbuiltLighting(allocator, levels.Session(), tryout, lightBake,
                                         lightingPreferences);
    // 구운 조명을 보는 보기 모드의 자료다(Docs/Design/Ignis 14.19.7절). 패널보다 먼저 만든다.
    ShellLightingViewFeed lightingViews(allocator, levels.Session(), assets.Session());
    ShellLightingSettingsNotice lightingSettingsNotice(allocator, levels.Session(), shaper.Value());
    // navmesh 짓기와 그 설정이다(Docs/Design/Navigation 15.7절). 사람 없는 실행은 사용자 설정
    // 파일을 쓰지 않는다.
    ShellNavigationPreferences navigationPreferences(args.settings);
    if (args.settings != nullptr && !headless) {
        navigationPreferences.Attach(*args.settings, platform::PhysicalFileSystem());
    }

    ShellNavigationBuild navigationBuild(allocator, {.levels = &levels.Session(),
                                                     .tryout = &tryout,
                                                     .preferences = &navigationPreferences,
                                                     .notifications = &notifications});
    ShellLightBake* shellLightBake = &lightBake;
    levels.SetCloseBlocker(Delegate<bool()>::CreateLambda(
        [shellLightBake]() noexcept { return shellLightBake->WarnIfBuilding(); }));
    ROCKS_ON_SCOPE_EXIT {
        levels.SetCloseBlocker({});
    };
    // 스크립트를 다시 읽으면 문서의 판은 그대로인 채 편집 World의 객체가 새 것이 된다. 굽던 조명이
    // 바뀐 장면을 다시 읽게 한다(Docs/Design/Ignis 14.20.9절).
    sparksEditScripts.SetObjectsListener(
        [](void* bake) noexcept { static_cast<ShellLightBake*>(bake)->NoteEdited(); },
        shellLightBake);
    ROCKS_ON_SCOPE_EXIT {
        sparksEditScripts.SetObjectsListener(nullptr, nullptr);
    };

    // 종류 조회의 부모 사슬은 셸 타입 세션으로 걷는다(33장 STD147 — 에셋 재료보다 먼저 뗀다).
    // 편집기 없는 엔진 형식의 기본 종류도 등록한다(STD148). 실패하면 그 형식들은 일반 아이콘과
    // 도구 이름으로 보인다(셸은 계속).
    kinds.SetTypes(&assets.Types());
    ROCKS_ON_SCOPE_EXIT {
        kinds.SetTypes(nullptr);
    };
    // 종류 문맥 메뉴 사슬이다(33.11절 2 — 메뉴 등록부는 셸 모듈 수명이라 이 함수보다 오래 산다).
    kinds.AttachMenus(&menus);
    ROCKS_ON_SCOPE_EXIT {
        kinds.AttachMenus(nullptr);
    };
    // 셸 에셋 편집 세션이다(33장 STD151 — 레벨 세션의 문서 테이블을 쓰므로 레벨 재료 뒤에 만들어
    // 먼저 부순다). 시작하지 못하면 에셋 문서를 열지 못한 채 계속한다(원인은 Error).
    ShellAssetEditing assetEditing(allocator, assets.Session(), levels.Session(),
                                   &extensions.AssetPreSave());
    assetEditing.SetNotifications(&notifications);
    levels.SetNotifications(&notifications);
    // 끈 플러그인의 타입이 있는 레벨을 열면 그 플러그인을 알린다(Docs/Design/BuildTargets 3.15절).
    ShellMissingPlugins missingPlugins(allocator, plugins, *args.modules, notifications);
    levels.SetMissingPlugins(&missingPlugins);
    ROCKS_ON_SCOPE_EXIT {
        levels.SetMissingPlugins(nullptr);
    };
    // 뺀 객체를 버리고 저장할 길을 알린다(BD65). 듣지 못해도 레벨은 읽기 전용으로 열린다.
    ShellMissingObjects missingObjects(allocator, levels.Session(), missingPlugins, notifications,
                                       shaper.Value());
    if (auto started = missingObjects.Start(); !started) {
        Log::Error(LogEditorFramework,
                   "Levels with missing objects cannot be made editable in this session ({Error})",
                   ErrorCodeName(started.Error()));
    }

    if (auto started = assetEditing.Start(); !started) {
        Log::Error(LogEditorFramework,
                   "Asset editing could not start ({Error}); asset windows cannot open",
                   ErrorCodeName(started.Error()));
    }

    // 에셋 창의 끌기 중에는 굽기가 고친 장면을 읽지 않는다(Docs/Design/Ignis 14.20.9절).
    lightBake.SetAssetEditing(&assetEditing.Editing());
    ROCKS_ON_SCOPE_EXIT {
        lightBake.SetAssetEditing(nullptr);
    };

    // 에셋 패키지 변경을 편집 World 서비스에 넘긴다(40장 40.19절 2 — 지형 TNR23 2). 에셋 편집
    // 기반 뒤에 만들어 먼저 부순다. 걸지 못하면 서비스가 에셋 변경을 모른 채 계속한다(원인은
    // Error).
    EditorWorldAssetNotices worldAssetNotices(assetEditing.Editing(), worldServices);
    if (assetEditing.IsStarted()) {
        if (auto started = worldAssetNotices.Start(); !started) {
            Log::Error(LogEditorFramework,
                       "Asset change notices for editor World services could not start "
                       "({Error}); services do not see asset edits",
                       ErrorCodeName(started.Error()));
        }
    }

    ShellAssetKinds shellKinds(allocator);
    if (auto registered = shellKinds.Register(kinds, assets.Types(), &assetEditing); !registered) {
        Log::Error(LogEditorFramework,
                   "The engine asset kinds could not be registered ({Error}); their assets are "
                   "shown with the generic icon",
                   ErrorCodeName(registered.Error()));
    }

    // 최근 프로젝트와 다른 프로젝트로 다시 띄우기다(30.4절 8 ST7c). 지금 프로젝트는 절대 기술자
    // 경로로 둔다(self-test 임시 프로젝트·snapshot은 이름이 없어 엔진 전용과 같다). 사람 없는
    // 실행은 사용자 최근 파일을 읽지도 쓰지도 않는다(STD36과 같다). 패널·메뉴가 날 참조로 쥐므로
    // 등록부·메뉴보다 먼저 만들어 나중에 부순다.
    String currentDescriptor(allocator);
    if (!projectDirectory.IsEmpty() && !scratchProject && !args.projectName.IsEmpty()) {
        if (auto made = ShellProjectSwitch::MakeDescriptorPath(allocator, projectDirectory,
                                                               args.projectName, currentDescriptor);
            !made) {
            Log::Warning(LogEditorFramework,
                         "The open project's file path could not be made ({Error}); it is not "
                         "added to the recent project list",
                         ErrorCodeName(made.Error()));
        }
    }

    RecentProjects recent(allocator);
    const bool recentLoaded = !headless && LoadRecentProjects(allocator, recent);
    CreatedProjectPaths createdPaths(allocator);
    if (!headless) {
        LoadCreatedProjectPaths(allocator, createdPaths);
    }

    // "Load on Startup"이다(43장 STD262 — Editor Preferences가 보이고 바꾼다). 사람 없는 실행은
    // 파일에 붙지 않는다.
    StartupProject startup(allocator);
    if (!headless) {
        startup.OpenUserFile();
        startup.SetCurrentProject(currentDescriptor.View());
    }

    // 다시 띄우기 인자다. 자동 로드로 연 프로젝트는 위치 인자가 없어 여기서 더한다.
    Array<StringView> restartArguments(allocator);
    if (auto built =
            BuildRestartArguments(args.launchArguments, currentDescriptor.View(), restartArguments);
        !built) {
        Log::Error(LogEditorFramework, "The restart arguments could not be built ({Error})",
                   ErrorCodeName(built.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    // 나가기·프로젝트 바꾸기 저장 물음이다(33.10절 10 ST8d2c — 레벨 물음 다음 Save Content). 에셋
    // 편집이 시작되지 않았으면 에셋 패키지를 묻지 않는다(열린 에셋 문서가 없다).
    // 끊긴 참조 때문에 거부된 저장은 에셋 창과 Save Content가 같은 창으로 묻는다(60장).
    ShellMissingReferences missingReferences(allocator, assetEditing, shaper.Value());
    ShellSaveContent saveContent(allocator, assetEditing, shaper.Value());
    saveContent.SetMissingReferences(&missingReferences);
    saveContent.SetKinds(&kinds);
    saveContent.SetLevelSaving(ShellSaveContent::SaveLevelCallback::CreateLambda(
        [&levels]() noexcept { return levels.SaveLevel(); }));
    levels.SetSaveContent(assetEditing.IsStarted() ? &saveContent : nullptr);
    ROCKS_ON_SCOPE_EXIT {
        levels.SetSaveContent(nullptr);
    };
    ShellExitPrompts exits(levels, assetEditing.IsStarted() ? &saveContent : nullptr);
    exits.SetLeaveBlocker(Delegate<bool()>::CreateLambda(
        [shellLightBake]() noexcept { return shellLightBake->WarnIfBuilding(); }));
    // 확장의 저장하지 않은 일(번역 등 — Docs/Design/Localization 7.10절)은 에셋 창 다음에 묻는다.
    ShellUnsavedWork unsavedWork(allocator, extensions, shaper.Value());
    exits.SetUnsavedWork(&unsavedWork);
    // 폴더 Save All 서비스다(36장 36.3절 13 — 패널 등록부보다 먼저 만들어 나중에 부순다).
    ShellFolderSaving folderSaving(allocator, assetEditing.IsStarted() ? &saveContent : nullptr,
                                   levels.Session(),
                                   ShellFolderSaving::SaveLevelCallback::CreateLambda(
                                       [&levels]() noexcept { return levels.SaveLevel(); }));
    // Advanced Copy Here 앞 저장 물음은 나가기와 같은 사슬이다(36장 36.3절 23).
    folderSaving.SetPrompts(&exits);
    if (auto bound = folderSaving.BindCommands(*levels.MainFrameCommands()); !bound) {
        Log::Error(LogEditorFramework, "The Save All commands could not be bound ({Error})",
                   ErrorCodeName(bound.Error()));
    }

    ShellProjectSwitch projectSwitch(allocator, &exits, notifications, args.executablePath,
                                     restartArguments.View(), currentDescriptor.View());
    projectSwitch.SetTextContextProvider(args.textService);

    auto content = BuildShellContent(allocator, makeLabel, resources, shaper.Value());
    if (!content) {
        Log::Error(LogEditorFramework, "The shell content could not be built ({Error})",
                   ErrorCodeName(content.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    // 등록부는 창 집합보다 먼저 만들어 나중에 부순다(창 안 독 탭이 spawner로 등록 항목을 가리킨다 —
    // 창이 먼저 사라져야 한다). 독 영역(content)은 등록부보다 오래 살지만 부술 때 spawner를
    // 부르지 않는다.
    // Output Log 패널 재료다(21.3절 — 호스트가 준 고리). 패널 내용 함수가 날 포인터로 쥐므로
    // 등록부·창 집합보다 먼저 만들어 나중에 부순다.
    // 콘솔은 상태 표시줄 입력(창마다)과 Output Log 탭이 함께 쓴다(44.4.3 2). Tryout이 돌면 그
    // 세션의 설정에 말한다. 사람 없는 실행은 사용자 이력 파일을 쓰지 않는다(STD36).
    ui::ConsoleSession console(allocator, args.settings,
                               ui::ConsoleSession::ActiveSettings::CreateLambda(
                                   [&tryout]() noexcept { return tryout.TryoutSettings(); }));
    if (!headless) {
        LoadConsoleHistory(allocator, console);
    }

    ShellOutputLogPreferences outputLogPreferences(allocator);
    if (!headless && args.settings != nullptr) {
        outputLogPreferences.Attach(*args.settings, platform::PhysicalFileSystem());
    }

    tryout.SetOnStarting(Delegate<void()>::CreateRaw(&outputLogPreferences,
                                                     &ShellOutputLogPreferences::OnTryoutStarting));
    ROCKS_ON_SCOPE_EXIT {
        tryout.SetOnStarting({});
    };
    ShellOutputLog outputLog{.sink = args.logSink,
                             .shaper = args.logSink ? SharedPtr<ui::TextShaper>(shaper.Value())
                                                    : SharedPtr<ui::TextShaper>(),
                             .view = {},
                             .console = &console,
                             .menus = &menus,
                             .preferences = &outputLogPreferences};
    // 저장하지 않은 에셋 변경을 viewport와 Tryout에 보인다(50장). 소스와 장면 연결이 선 뒤 켠다.
    ShellUnsavedEditsView unsavedEditsView(assetEditing.Editing(), assetSource, sceneConnection);
    ShellUnsavedEdits unsavedEdits(allocator, assets.Session().Packages(),
                                   platform::PhysicalFileSystem(),
                                   assets.Session().Layout().SavedDirectory(), unsavedEditsView);
    // 적용해야 레벨에 보이는 편집 창(머티리얼)이 쓴다(MaterialEditor 12.4절).
    ShellAppliedEdits appliedEdits(allocator, assetEditing.Editing(), unsavedEdits);
    // 에셋 썸네일이다(52장). 만드는 일감이 미리보기 서비스를 쓰므로 그 뒤에 만들어 먼저 부순다.
    // 패널과 선택기의 재료라 등록부보다 먼저 만든다.
    ShellThumbnails thumbnails(allocator, {.index = assets.Session().Service().Index(),
                                           .kinds = kinds,
                                           .extensions = extensions,
                                           .renderer = renderer,
                                           .scenes = scenes,
                                           .preview = {.worlds = &previewWorlds,
                                                       .scenes = &scenes,
                                                       .textures = &textures,
                                                       .commands = &commands,
                                                       .menus = &menus,
                                                       .settings = args.settings},
                                           .tryout = tryout,
                                           .sceneConnection = sceneConnection,
                                           .unsavedEdits = unsavedEdits,
                                           .packages = assets.Session().Packages()});
    thumbnails.Start(assets.Session().Layout().IntermediateDirectory());
    levels.SetSavedHandler(ShellLevels::SavedHandler::CreateLambda(
        [&thumbnails](AssetId level) noexcept { thumbnails.RefreshLevel(level); }));
    ROCKS_ON_SCOPE_EXIT {
        levels.SetSavedHandler({});
    };
    // 에셋 브라우저 연결이다(29장 ST6b3d 세부 5, 20.10절 STD162). 패널 내용(Asset Browser 보기)이
    // 걸고 떼며 앞에 내기는 그 보기의 PanelContext::host(등록부)가 하므로 등록부보다 먼저 만들어
    // 나중에 부순다.
    ShellAssetBrowsing assetBrowsing(allocator);
    // 에셋 선택기는 기능 모듈 공장이 만든다(33.13절 4 — 공장이 없으면 Open Level이 꺼진다).
    assetBrowsing.SetNotifications(&notifications);
    assetBrowsing.SetPickerSource(&extensions, {.allocator = &allocator,
                                                .assets = &assets.Session(),
                                                .types = &assets.Types(),
                                                .kinds = &kinds,
                                                .thumbnails = &thumbnails.Service(),
                                                .shaper = shaper.Value(),
                                                .lease = {}});
    levels.SetAssetBrowsing(&assetBrowsing);
    ROCKS_ON_SCOPE_EXIT {
        levels.SetAssetBrowsing(nullptr);
    };
    // 소스 열기 서비스다(ScriptRuntime 32.122절 d1-D2 — 패널 재료라 등록부보다 먼저 만들어 나중에
    // 부순다). VS Code 첫 인자는 연 프로젝트 폴더다.
    source_code::PlatformSourceCodeLauncher sourceLauncher(allocator);
    SourceCodeAccess sourceCode(allocator, sourceLauncher, args.settings, notifications);
    if (auto set = sourceCode.SetProjectDirectory(projectDirectory); !set) {
        Log::Warning(LogEditorFramework,
                     "The project folder could not be kept for opening source files ({Error}); "
                     "Visual Studio Code opens files without it",
                     ErrorCodeName(set.Error()));
    }

    // 원문을 만들고 그 클래스를 기다리는 명령이 쓰는 Sparks 재료다(LevelScript 11.10절 LS4c5 — 패널
    // 재료라 등록부보다 먼저 만들어 나중에 부순다). 저장 compile은 뒤에서 단다.
    ShellSparksProject sparksProject(allocator, tryoutScripts, sparksEditScripts);

    // Message Log listing 등록부다(ScriptRuntime 32.126절 d3-D2 — 패널 재료라 등록부보다 먼저
    // 만들어 나중에 부순다).
    MessageLogRegistry messageLogs(allocator);
    // 레벨 viewport로 키를 보내는 길이다(37.17절 STD276 — 패널 재료라 등록부보다 먼저 만든다).
    LevelViewportKeys levelKeys;
    PanelRegistry panels(allocator, *content.Value().area, MakeLabelFactory(allocator, labelShaper),
                         PanelServices{.shaper = shaper.Value(),
                                       .assets = &assets.Session(),
                                       .assetEvents = &assets.Events(),
                                       .types = &assets.Types(),
                                       .kinds = &kinds,
                                       .levels = &levels.Session(),
                                       .worldView = &tryout.PanelWorld(),
                                       .menus = &menus,
                                       .commands = &commands,
                                       .mainFrameCommands = levels.MainFrameCommandList(),
                                       .tryout = &tryout,
                                       .lighting = &unbuiltLighting,
                                       .lightingViews = &lightingViews,
                                       .navigation = &navigationBuild,
                                       .notifications = &notifications,
                                       .assetBrowsing = &assetBrowsing,
                                       .saving = &folderSaving,
                                       .settings = args.settings,
                                       .modules = args.modules,
                                       .sourceCode = &sourceCode,
                                       .sparks = &sparksProject,
                                       .messageLogs = &messageLogs,
                                       .scenes = &scenes,
                                       .startupProject = &startup,
                                       .levelKeys = &levelKeys,
                                       .tryoutViewports = &tryoutViewports,
                                       .thumbnails = &thumbnails.Service(),
                                       .renderer = &renderer});
    // 에셋 편집기 host다(33장 STD150·MaterialEditor 5.7절 — 여는 함수가 없는 종류의 대체 여는 쪽,
    // 등록 편집기 또는 기본 공장). 에셋 편집 세션 뒤에 만들어 먼저 부순다. 창 집합에는 주 창을 만든
    // 뒤 붙고 집합보다 먼저 뗀다.
    ShellAssetEditors assetEditors(allocator, assetEditing, extensions, menus, makeLabel,
                                   shellCommands.Generic(), shellCommands.AssetEditor(),
                                   commands.Bindings(), shaper.Value(), &assetBrowsing, headless,
                                   {.worlds = &previewWorlds,
                                    .scenes = &scenes,
                                    .textures = &textures,
                                    .renderer = &renderer,
                                    .text = &font,
                                    .commands = &commands,
                                    .menus = &menus,
                                    .settings = args.settings});
    assetEditors.SetThumbnails(&thumbnails.Service());
    assetEditors.SetAssetEvents(&assets.Events());
    assetEditors.SetHostProfile(&hostProfile);
    assetEditors.SetAppliedEdits(&appliedEdits);
    assetEditors.SetMissingReferences(&missingReferences);
    // 주 독 영역의 배치 저장·복원이다(Docs/Design/RocksStrata 20.4절). 사람 없는 실행은 사용자
    // 파일을 쓰지 않는다(STD36).
    ShellLayout layout(allocator, *content.Value().area);
    if (!headless) {
        // 사용자 단축키 파일이다(26장 STD87 — 기능 모듈 셋이 모두 올라온 뒤).
        EnableKeyBindingsFile(allocator, commands);
        if (auto enabled = layout.EnableUserFile(); !enabled) {
            Log::Error(LogEditorFramework, "The panel layout file could not be set up ({Error})",
                       ErrorCodeName(enabled.Error()));
            return ExitCode(ShellExit::WindowFailed);
        }

        // 에셋 편집기 배치 파일도 셸 배치 폴더다(MaterialEditor 5.7절 ME1b3 세부 9·11). 폴더를 찾지
        // 못하면 에셋 편집기 배치 없이 연다.
        String editorLayouts(allocator);
        Result<void> editorLayoutsReady = UserLayoutsDirectory(editorLayouts);
        if (editorLayoutsReady) {
            editorLayoutsReady = assetEditors.EnableLayoutFiles(editorLayouts.View());
        }

        if (!editorLayoutsReady) {
            Log::Error(LogEditorFramework,
                       "The asset editor layout files could not be set up ({Error}); asset "
                       "editor layouts are not saved or restored this run",
                       ErrorCodeName(editorLayoutsReady.Error()));
        }
    }

    // 셸 주 메뉴 등록이다(25장 STD81). 메뉴 동작이 패널 등록부·배치·레벨을 가리키므로 그보다 나중에
    // 만들어 먼저 놓는다(소멸이 소유자를 놓는다).
    // 사용자 파일 저장 실패 알림이다(27장 STD95 — 메뉴 Save Layout이 가리키므로 메뉴보다 먼저).
    ShellFileNotices fileNotices(allocator, commands, notifications);
    if (auto attached = fileNotices.Attach(); !attached) {
        Log::Error(LogEditorFramework, "The user file notices could not attach ({Error})",
                   ErrorCodeName(attached.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    // 작업 진행 표시다(28장 STD99 — 상태 표시줄 진행 영역·실패 알림). 실패 알림 단추가 가리키므로
    // 창 집합보다 먼저 만들어 나중에 부순다.
    ShellProgress progress(allocator, notifications, content.Value().progress.Get());
    // 프레임 설정 sync다(31장 세부 11). 백그라운드 갱신이 가리키므로 창 집합보다 먼저 만든다.
    ShellSettingsSync settingsSync(args.settings);
    progress.Initialize();
    // 자동 저장이다(32장 STD141 — 프로젝트가 열린 사람 실행만). 프레임 갱신·입력 전처리기가
    // 가리키므로 창 집합보다 먼저 만들어 나중에 부순다. 레벨·에셋 재료보다 먼저 부서진다(소멸자가
    // 레벨 세션에서 뗀다). 시작하지 못하면 자동 저장 없이 계속한다(원인은 Error).
    UniquePtr<ShellAutosave> autosave;
    if (!headless && !projectDirectory.IsEmpty()) {
        auto made = UniquePtr<ShellAutosave>::TryMake(
            allocator, allocator, assets.Session().Packages(), platform::PhysicalFileSystem(),
            assets.Session().Layout(), notifications, args.settings, &levels.Session());
        if (!made) {
            Log::Error(LogEditorFramework, "The shell autosave could not be made ({Error})",
                       ErrorCodeName(made.Error()));
            return ExitCode(ShellExit::WindowFailed);
        }

        autosave = Move(made.Value());
        if (assetEditing.IsStarted()) {
            (void)autosave->SetAssetEditing(&assetEditing);
        }

        if (auto started = autosave->Start(DateTime::UtcNow()); !started) {
            Log::Error(LogEditorFramework,
                       "Autosave could not start ({Error}); the editor runs without autosave",
                       ErrorCodeName(started.Error()));
            autosave.Reset();
        }
    }

    // Sparks 리터럴 사전이다(34장 STD172 — 기능 모듈이 모두 올라온 뒤라 CVar가 다 있다). 사람 없는
    // 실행은 파일을 쓰지 않는다(STD174 — self-test는 메모리 글자를 본다). 프레임 갱신이 가리키므로
    // 창 집합보다 먼저 만든다.
    ShellSparksDictionary sparksDictionary(allocator, assets.Session().Layout(), plugins,
                                           args.settings);
    if (auto started = sparksDictionary.Start(headless ? SparksDictionaryOutput::Text
                                                       : SparksDictionaryOutput::WatchedFile);
        !started) {
        Log::Error(LogEditorFramework, "The Sparks dictionary export could not start ({Error})",
                   ErrorCodeName(started.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    // Sparks 저장 compile이다(ScriptRuntime 35장 32.97절 b-D9 — 프로젝트 폴더 감시 → SDK 빌드
    // 도구의 sparks 명령). 사람 없는 실행은 하지 않는다(결정적 검사 — f-D3). 프레임
    // 갱신·Tryout·다시 빌드 창이 가리키므로 창 집합보다 먼저 만들고, process를 먼저 만들어 나중에
    // 부순다(돌던 자식을 끝낸다).
    SdkBuildTool sparksTool;
    ErrorCode sparksToolProblem = ErrorCode::None;
    if (!headless && !tryoutScripts.projectDirectory.IsEmpty()) {
        if (auto found = FindSdkBuildTool(args.executablePath, sparksTool); !found) {
            sparksToolProblem = found.Error();
        }
    }

    PlatformProjectBuildProcess sparksProcess;
    ShellSparksSave sparksSave(allocator, sparksProcess, tryoutScripts, sparksTool.Tool(),
                               sparksTool.SdkRoot(), sparksToolProblem);
    if (auto started = sparksSave.Start(headless ? SparksSaveMode::Off : SparksSaveMode::Watched);
        !started) {
        Log::Error(LogEditorFramework, "The Sparks save compile could not start ({Error})",
                   ErrorCodeName(started.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    sparksProject.Connect(&sparksSave, sparksTool.SdkRoot());
    ROCKS_ON_SCOPE_EXIT {
        sparksProject.Connect(nullptr, {});
    };

    // 은퇴 결과 알림과 Retire ID 흐름이다(37-EI6f4d.ko.md 32.127절 d4-D5). 은퇴 부품은 listing보다
    // 먼저 만들어 나중에 부순다(listing 행 메뉴가 가리킨다).
    sparksSave.SetNotifications(&notifications);
    ROCKS_ON_SCOPE_EXIT {
        sparksSave.SetNotifications(nullptr);
    };
    ShellSparksRetire sparksRetire(allocator, shaper.Value(), sparksSave, notifications);

    // Message Log의 Sparks listing과 진단 있는 compile 실패 알림의 Show Message Log다(32.126절
    // d3-D3·d3-D4). 저장 compile보다 먼저 부서지고 등록부·진행 소비자에서 먼저 뗀다.
    ShellSparksMessageLog sparksMessageLog(sparksSave.Diagnostics(), &sparksRetire);
    if (auto registered = messageLogs.Register(
            SparksMessageLogId, ShellSparksMessageLog::DisplayName(), sparksMessageLog);
        !registered) {
        Log::Error(LogEditorFramework, "The Sparks message log could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    progress.SetFailureMessageLogFinder(ShellProgress::FailureMessageLogFinder::CreateLambda(
        [&sparksSave, shellLightBake](ProgressTaskId task) noexcept {
            if (shellLightBake->FailedTask() == task) {
                return LightingResultsLogId;
            }

            return sparksSave.FailedWithDiagnostics(task) ? SparksMessageLogId : StringView();
        }));
    ROCKS_ON_SCOPE_EXIT {
        progress.SetFailureMessageLogFinder({});
        (void)messageLogs.Unregister(SparksMessageLogId);
    };

    // 조명 굽기 결과 listing이다(Docs/Design/Ignis 14.16.7절 — UE Lighting Results).
    if (auto registered = messageLogs.Register(
            LightingResultsLogId, ShellLightingResults::DisplayName(), lightingResults);
        !registered) {
        Log::Error(LogEditorFramework, "The lighting results could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    ROCKS_ON_SCOPE_EXIT {
        (void)messageLogs.Unregister(LightingResultsLogId);
    };

    // Play가 감시가 아는 소스 상태를 쓴다(b-D8). 저장 compile보다 Tryout이 오래 살므로 먼저 뗀다.
    tryout.SetSparksSave(&sparksSave);
    ROCKS_ON_SCOPE_EXIT {
        tryout.SetSparksSave(nullptr);
    };

    // Compile Sparks Scripts 명령이다(ScriptRuntime 36장 32.121절 c2-D4 — Ctrl+Alt+F11, Tools ›
    // Programming, 상태 표시줄 Compile 단추). 저장 compile보다 나중에 만들어 먼저 부순다(항목
    // 동작이 가리킨다). 메뉴 factory·프레임 갱신이 가리키므로 창 집합보다 먼저 만든다.
    ShellSparksCommands sparksCommands(allocator, menus, sparksSave);
    if (auto initialized = sparksCommands.Initialize(shellCommands.Sparks(), commands.Bindings());
        !initialized) {
        Log::Error(LogEditorFramework, "The Sparks commands could not be made ({Error})",
                   ErrorCodeName(initialized.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    // 시작 때 자동 저장 복구 창이다(32장 STD144 — 지난 세션 항목이 있으면 첫 프레임 뒤 연다).
    // 프레임 갱신이 가리키므로 창 집합보다 먼저 만들고, 창 집합이 부서지기 전에 뗀다.
    AutosaveRestoreWindow restoreWindow(allocator, shaper.Value(), autosave.Get(), &levels);
    // 시작 레벨과 마지막 레벨 기록이다(38장 STD204 세부 1·2). 프레임 갱신이 가리키므로 창 집합보다
    // 먼저 만든다. 사람 없는 실행은 lastLevel을 쓰지 않는다(파일 없음 — STD36).
    ShellStartupLevel startupLevel(allocator, levels.Session(),
                                   ShellStartupLevel::OpenFunction::CreateLambda(
                                       [&levels](AssetId id, AssetDiagnostic* failure) noexcept {
                                           return levels.OpenLevelQuiet(id, failure);
                                       }),
                                   assets.Session(), notifications, args.settings,
                                   headless ? nullptr : &platform::PhysicalFileSystem());

    // 게임 모듈을 붙이지 못한 프로젝트의 다시 빌드 창이다(30장 30.4절 7 ST7d3 — 사람이 보는
    // 실행만, 사람 없는 실행은 호스트가 이미 끝냈다). 창 단추가 가리키므로 창 집합보다 먼저 만들어
    // 나중에 부순다.
    UniquePtr<ProjectRebuildWindow> rebuildWindow;
    if (args.projectRebuild.failed && !headless) {
        auto made = UniquePtr<ProjectRebuildWindow>::TryMake(
            allocator, allocator, shaper.Value(), args.projectRebuild, args.executablePath,
            restartArguments.View());
        if (!made) {
            Log::Error(LogEditorFramework, "The project rebuild window could not be made ({Error})",
                       ErrorCodeName(made.Error()));
            return ExitCode(ShellExit::WindowFailed);
        }

        rebuildWindow = Move(made.Value());
        // 한 번에 도구 하나다(b-D7 — 다시 빌드가 저장 compile을 붙잡는다).
        rebuildWindow->SetSparksSave(&sparksSave);
    }

    // 프로젝트 창이다(30장 STD126 개정 17, 43.4.3절 — 메뉴가 열므로 메뉴보다 먼저, 창 집합은 주
    // 창을 만든 뒤 단다). 사람 없는 실행은 도구를 찾지 않는다.
    ProjectsWindow projectsWindow(allocator, shaper.Value(),
                                  {.recent = recent,
                                   .created = createdPaths,
                                   .projects = projectSwitch,
                                   .images = icons,
                                   .executablePath = headless ? StringView() : args.executablePath,
                                   .configuration = args.buildConfiguration,
                                   .hidden = headless});
    // 주 창의 Home·레벨 탭이다(43.4.4절). Home 화면이 프로젝트 창을 열므로 그 뒤에 만들고, 창
    // 집합보다 나중에 부순다.
    struct HomeParts {
        Allocator& allocator;
        SharedPtr<ui::TextShaper> shaper;
        RecentProjects& recent;
        ShellProjectSwitch& projects;
        EditorNotifications& notifications;
        StartupProject& startup;
        ProjectsWindow& window;
        ui::UiRenderer& renderer;
    };
    HomeParts homeParts{.allocator = allocator,
                        .shaper = shaper.Value(),
                        .recent = recent,
                        .projects = projectSwitch,
                        .notifications = notifications,
                        .startup = startup,
                        .window = projectsWindow,
                        .renderer = renderer};
    Delegate<void()> reloadProjects;
    if (recentLoaded) {
        // 다른 에디터가 바꾼 목록도 보인다. 열린 프로젝트 창은 새 목록으로 다시 묶는다.
        reloadProjects = Delegate<void()>::CreateLambda([&homeParts]() noexcept {
            (void)LoadRecentProjects(homeParts.allocator, homeParts.recent);
            homeParts.window.Refresh();
        });
    }

    ShellMajorTabs majorTabs(allocator, content.Value(), shaper.Value());
    if (auto initialized = majorTabs.Initialize(
            ShellMajorTabs::HomeFactory::CreateLambda(
                [&homeParts]() noexcept -> Result<SharedPtr<HomeView>> {
                    auto view = SharedPtr<HomeView>::TryMake(
                        homeParts.allocator, homeParts.allocator, homeParts.shaper,
                        homeParts.recent, homeParts.projects, homeParts.notifications,
                        homeParts.startup, homeParts.renderer);
                    if (!view) {
                        return view;
                    }

                    auto built =
                        view.Value()->Initialize(Delegate<void(ProjectsWindowMode)>::CreateRaw(
                                                     &homeParts.window, &ProjectsWindow::Show),
                                                 HomeNotificationPlace::Window);
                    return built ? Move(view) : Result<SharedPtr<HomeView>>::Failure(built.Error());
                }),
            Move(reloadProjects));
        !initialized) {
        Log::Error(LogEditorFramework, "The main window tabs could not be built ({Error})",
                   ErrorCodeName(initialized.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    // 레벨 쪽에 무언가를 보이는 동작은 레벨 탭을 먼저 앞으로 낸다(43.4.4절 5).
    const auto showLevel = [&majorTabs]() noexcept {
        return Delegate<void()>::CreateRaw(&majorTabs, &ShellMajorTabs::ShowLevel);
    };
    panels.SetAreaRevealer(showLevel());
    layout.SetAreaRevealer(showLevel());
    levels.SetLevelRevealer(showLevel());
    levels.SetTitleHandler(
        ShellLevels::TitleHandler::CreateRaw(&majorTabs, &ShellMajorTabs::SetLevelTitle));
    projectSwitch.SetCurrentProjectAction(showLevel());
    ROCKS_ON_SCOPE_EXIT {
        panels.SetAreaRevealer({});
        layout.SetAreaRevealer({});
        levels.SetLevelRevealer({});
        levels.SetTitleHandler({});
        projectSwitch.SetCurrentProjectAction({});
    };
    ShellAboutWindow about(allocator, shaper.Value());
    ShellMenus shellMenus(menus, panels, layout, levels, fileNotices, recent, projectSwitch,
                          projectsWindow, about);
    if (auto registered = shellMenus.Register(); !registered) {
        Log::Error(LogEditorFramework, "The shell menus could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    // Build 메뉴의 조명 항목이다(Docs/Design/Ignis 14.16.7절).
    ShellLightingMenu lightingMenu(menus, lightBake, lightingPreferences);
    if (auto registered = lightingMenu.Register(); !registered) {
        Log::Error(LogEditorFramework, "The lighting menu could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    // 그 아래의 navigation 항목이다(Docs/Design/Navigation 15.7절).
    ShellNavigationMenu navigationMenu(menus, navigationBuild, navigationPreferences);
    if (auto registered = navigationMenu.Register(); !registered) {
        Log::Error(LogEditorFramework, "The navigation menu could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    // 에셋 편집기 공통 메뉴다(MaterialEditor 5.7절 세부 5 — Window·Tools·Help가 주 창 메뉴를
    // 부모로 둔다).
    if (auto registered = assetEditors.RegisterMenus(); !registered) {
        Log::Error(LogEditorFramework, "The asset editor menus could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    if (auto registered = sparksCommands.Register(); !registered) {
        Log::Error(LogEditorFramework,
                   "The Compile Sparks Scripts menu entries could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    // 닫은 에셋의 메모리를 프레임마다 나누어 돌려준다(AssetSystem 7.1절 30).
    ShellPackageReclaim packageReclaim(assets.Session());

    // 창 제목·창 단추 툴팁도 같은 레이블 factory로 묶는다(언어 전환을 따른다).
    // Tryout 세션이 있으면 유휴 대기를 짧게 한다(35.13절 9 — 그리는 것이 없어도 셸 프레임마다
    // RunFrame이 돈다, STD180). 대상이 많아 delegate 안에 직접 담지 않는다 — 창 집합보다 먼저
    // 만들어 나중에 부서진다(창 집합이 쥔 delegate가 가리키는 동안 산다).
    struct BackgroundTargets {
        ShellSettingsSync* settings;
        ShellAssets* assets;
        ShellLevels* levels;
        ShellProgress* progress;
        const ShellTryout* tryout;
        const ShellAssetSource* assetSource;
        const ShellLightingValidity* lightingValidity;
        const ShellLightBake* lightBake;
        const ShellUnbuiltLighting* unbuiltLighting;
        const ShellLightingViewFeed* lightingViews;
        const ShellNavigationBuild* navigationBuild;
        const ShellSceneConnection* sceneConnection;
        const ShellSceneRendering* scenes;
        const SourceCodeAccess* sourceCode;
        const ShellUnsavedEdits* unsavedEdits;
        const ShellThumbnails* thumbnails;
        const ShellPackageReclaim* packageReclaim;
        const ShellExtensions* extensions;
    };
    BackgroundTargets backgroundTargets{.settings = &settingsSync,
                                        .assets = &assets,
                                        .levels = &levels,
                                        .progress = &progress,
                                        .tryout = &tryout,
                                        .assetSource = &assetSource,
                                        .lightingValidity = &lightingValidity,
                                        .lightBake = &lightBake,
                                        .unbuiltLighting = &unbuiltLighting,
                                        .lightingViews = &lightingViews,
                                        .navigationBuild = &navigationBuild,
                                        .sceneConnection = &sceneConnection,
                                        .scenes = &scenes,
                                        .sourceCode = &sourceCode,
                                        .unsavedEdits = &unsavedEdits,
                                        .thumbnails = &thumbnails,
                                        .packageReclaim = &packageReclaim,
                                        .extensions = &extensions};
    BackgroundTargets* background = &backgroundTargets;
    ui::UiWindowSet windows(allocator, renderer, {}, icons,
                            MakeLabelFactory(allocator, labelShaper));
    // 스크립트가 멈춰 있는 동안의 창이다. 창이 Tryout보다 먼저 사라진다.
    sparksDebug.SetWindows(&windows);
    ROCKS_ON_SCOPE_EXIT {
        sparksDebug.SetWindows(nullptr);
    };
    // 사람 없는 실행은 패널 창·대화상자도 화면에 띄우지 않는다(16.6절).
    windows.SetWindowsHidden(headless);
    // Tryout의 게임 UI는 그 화면이 든 창의 배치 뒤에 그린다(53.5a절).
    if (auto attached = tryout.SetWindows(&windows); !attached) {
        Log::Error(LogEditorFramework, "The Tryout game UI will not be drawn ({Error})",
                   ErrorCodeName(attached.Error()));
    }

    ROCKS_ON_SCOPE_EXIT {
        (void)tryout.SetWindows(nullptr);
    };
    // 끌기와 열린 메뉴를 보고 썸네일 만들기를 미룬다(52장 STD343).
    thumbnails.SetWindows(&windows);
    ROCKS_ON_SCOPE_EXIT {
        thumbnails.SetWindows(nullptr);
    };
    windows.SetFrameStats(args.frameStats);
    windows.SetFontText(&font);
    // 글자 거리장 정책은 ui.font.* 설정이다(Docs/Design/UiToolkit 49.2절 UO1b1 — 콘솔에서 바꾼 값이
    // 다음 그리기부터 반영된다). 설정 문맥이 없는 셸(시험 호스트)은 읽을 수 없어 기본 정책
    // 그대로다.
    if (args.settings != nullptr) {
        windows.SetFontRasterPolicySource(
            Delegate<text::FontRasterPolicy()>::CreateStatic(&ui::ReadUiFontRasterPolicy));
        windows.SetFontUnloadFacesSource(
            Delegate<bool()>::CreateStatic(&ui::ReadUiFontUnloadFacesOnFlush));
        windows.SetHangulWrappingSource(
            Delegate<text::HangulWrapping()>::CreateStatic(&ui::ReadUiHangulWrapping));
        windows.SetAccessibilityEnabledSource(
            Delegate<bool()>::CreateStatic(&ui::ReadUiAccessibilityEnabled));
    }

    // 개발 빌드는 모든 창에 키 보기(Ctrl+Alt+K — Docs/Design/Localization 7.8절)를 건다.
    if constexpr (!IsReleaseBuild) {
        if (auto attached = windows.SetTextKeyViewer(labelShaper); !attached) {
            Log::Error(LogEditorFramework, "The text key viewer could not be attached ({Error})",
                       ErrorCodeName(attached.Error()));
            return ExitCode(ShellExit::WindowFailed);
        }

        // 문구 위의 Ctrl+Alt+Shift+K는 그 화면과 함께 번역 패널로 간다(Localization 7.10절).
        ConnectTextPicker(allocator, windows, extensions);
    }

    // 셸 창은 에디터 UI 서비스를 직접 가리킨다(Localization 8.4절 LZ3f3 — Tryout 프레임 동안 기본
    // 공급자가 게임 미리보기로 바뀌어도, 그 안에서 중첩 셸 프레임이 그려도 에디터 UI 언어다).
    // 없으면(시험 호스트) 기본 공급자다.
    windows.SetTextContextProvider(args.textService);
    if (auto styled = windows.SetStyleRegistry(styles.Value().registry); !styled) {
        Log::Error(LogEditorFramework, "The shell styles could not be set ({Error})",
                   ErrorCodeName(styled.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    windows.SetAppStyle(StrataStyleName);
    // 탐색기에서 Asset Browser로 파일을 끌어 놓아 임포트한다(23.5절 세부 5 — 창을 더하기 전).
    windows.SetOsFileDragEnabled(true);
    // 에셋 세션 감시는 프레임 맨 앞에서 돈다(22.4절 2 — 디스크 변경을 색인에 반영하고 revision이
    // 바뀌면 패널에 알린다). 감시가 일을 미뤄 두지 않으므로 대기 시간을 줄이지 않는다.
    // 창 제목은 같은 자리에서 레벨 상태를 따른다(24.5절 세부 9 — 바뀔 때만 SetTitle).
    // 진행 표시는 그 뒤에 스냅샷을 당기고, 살아 있는 작업이 있으면 유휴 대기를 줄인다(28.5절 3 —
    // 막대가 움직이게).
    // 설정 sync가 맨 앞이다(hot reload 파일·다른 스레드 쓰기를 적용하고 설정 화면의
    // 바깥 변경 처리를 부른다).
    windows.SetBackgroundUpdate(Delegate<bool()>::CreateLambda([background]() noexcept {
        (void)background->settings->Tick();
        background->assets->Tick();
        background->levels->Tick();
        const bool progressPending = background->progress->Pull();
        // 소스에 준비 기록이 남았으면 유휴 대기를 줄인다(39.3절 4 — 프레임 갱신이 거둔다). viewport
        // 에셋 로드·업로드·연결 준비도 프레임이 거둔다(Rocks Strata 37.13절 4). Visual Studio 대기
        // 열기도 프레임이 와야 다시 해 본다(ScriptRuntime 36장 32.125절 d2-D4). 편집 World의 남은
        // 프레임 끝 갱신도 프레임이 한다(37.14절 4b STD232). 조명 유효성이 읽을 에셋도 프레임이
        // 정한 수만큼 읽는다(Ignis 14.9.10절). 조명 굽기와 다시 구울 물체 세기, 구운
        // 조명 보기의 자료도 프레임이 잇는다(Ignis 14.16.7·14.19.7절). 텍스처의 큰 mip이 올라오는
        // 동안에도 프레임을 이어서 돌려야 Realtime을 끈 viewport가 선명해진다(TextureStreaming
        // 5.7.7절).
        return progressPending || background->tryout->NeedsFrames() ||
               background->unsavedEdits->HasPendingWork() ||
               background->thumbnails->HasPendingWork() ||
               background->packageReclaim->HasPendingWork() ||
               background->assetSource->HasPendingWork() ||
               background->lightingValidity->HasPendingWork() ||
               background->lightBake->IsBuilding() ||
               background->unbuiltLighting->HasPendingWork() ||
               background->lightingViews->HasPendingWork() ||
               background->navigationBuild->HasPendingWork() ||
               background->sceneConnection->HasPendingWork() ||
               !background->scenes->AreTexturesSettled() ||
               background->levels->Session().HasPendingWorldFrame() ||
               background->sourceCode->HasPendingOpen() ||
               background->extensions->FrameExtensionsNeedFrames();
    }));
    // 진행 창은 창 집합을 바꿔도 되는 프레임 갱신에서 열고 닫는다(28.5절 5 — 백그라운드 갱신은
    // live resize 바로 그리기에서도 불린다). 창 집합이 부서지기 전에 창을 닫고 뗀다. 다시 빌드
    // 창도 같은 자리에서 열고 빌드 출력을 당긴다(30.4절 7 ST7d3).
    progress.AttachWindows(windows, shaper.Value(), content.Value().progressWindowStyle);
    // 자동 저장도 같은 자리다(32장 STD142 — 사본 쓰기를 live resize 바로 그리기 안에서 하지
    // 않는다). 모달 창·진행 창이 열린 프레임은 바쁨이다.
    // 프레임 갱신 대상이다(포인터가 많아 delegate 안에 직접 담지 않는다 — 이 함수가 끝날 때까지
    // 산다).
    struct FrameTargets {
        ShellAppliedEdits* appliedEdits;
        ShellUnsavedEdits* unsavedEdits;
        ShellAssetSource* assetSource;
        ShellLightingValidity* lightingValidity;
        ShellLightBake* lightBake;
        ShellUnbuiltLighting* unbuiltLighting;
        ShellLightingViewFeed* lightingViews;
        ShellLightingSettingsNotice* lightingSettingsNotice;
        ShellNavigationBuild* navigationBuild;
        ShellSceneConnection* sceneConnection;
        ShellTryout* tryout;
        ShellProgress* progress;
        ProjectRebuildWindow* rebuild;
        ShellAutosave* autosave;
        AutosaveRestoreWindow* restore;
        ShellStartupLevel* startup;
        ShellAssetEditors* assetEditors;
        ui::UiWindowSet* windows;
        ShellSparksDictionary* sparks;
        ShellSparksSave* sparksSave;
        ShellSparksDebug* sparksDebug;
        ShellSparksEditScripts* sparksEdit;
        ShellLevels* levels;
        ShellSparksCommands* sparksCommands;
        SourceCodeAccess* sourceCode;
        EditorWorldServices* worldServices;
        ShellThumbnails* thumbnails;
        ShellPackageReclaim* packageReclaim;
        ShellExtensions* extensions;
        ShellMajorTabs* majorTabs;
        // 화면 찍기를 켜지 않은 실행에서는 null이다(16.16절).
        ShellCaptureRequests* captures;
        // 셸 프레임 번호다(로그 프레임 칸 — STD180 3, 1부터).
        uint64 shellFrame = 0;
    };
    ShellCaptureRequests captureRequests(allocator);
    FrameTargets frameTargets{.appliedEdits = &appliedEdits,
                              .unsavedEdits = &unsavedEdits,
                              .assetSource = &assetSource,
                              .lightingValidity = &lightingValidity,
                              .lightBake = &lightBake,
                              .unbuiltLighting = &unbuiltLighting,
                              .lightingViews = &lightingViews,
                              .lightingSettingsNotice = &lightingSettingsNotice,
                              .navigationBuild = &navigationBuild,
                              .sceneConnection = &sceneConnection,
                              .tryout = &tryout,
                              .progress = &progress,
                              .rebuild = rebuildWindow.Get(),
                              .autosave = autosave.Get(),
                              .restore = &restoreWindow,
                              .startup = &startupLevel,
                              .assetEditors = &assetEditors,
                              .windows = &windows,
                              .sparks = &sparksDictionary,
                              .sparksSave = &sparksSave,
                              .sparksDebug = &sparksDebug,
                              .sparksEdit = &sparksEditScripts,
                              .levels = &levels,
                              .sparksCommands = &sparksCommands,
                              .sourceCode = &sourceCode,
                              .worldServices = &worldServices,
                              .thumbnails = &thumbnails,
                              .packageReclaim = &packageReclaim,
                              .extensions = &extensions,
                              .majorTabs = &majorTabs,
                              .captures =
                                  args.captureRequests.IsEmpty() ? nullptr : &captureRequests};
    FrameTargets* frame = &frameTargets;
    ShellAutosave* shellAutosave = autosave.Get();
    windows.SetFrameUpdate(Delegate<void()>::CreateLambda([frame]() noexcept {
        // 로그 프레임 번호는 셸 것이다(STD180 3 — Tryout Engine은 알리지 않는다). 그 뒤 Tryout
        // 시작·RunFrame·끝이다(STD179·STD180 — 셸 프레임 경계).
        Log::SetFrame(++frame->shellFrame);
        // 저장하지 않은 에셋 변경을 소스에 넘긴다(50.3절 — 같은 프레임의 소스 Tick이 쿠킹한다).
        frame->appliedEdits->Tick();
        frame->unsavedEdits->Tick();
        UpdateEditorHdrOutput(frame->windows->Renderer());
        // 소스 준비를 Tryout 프레임 앞에서 거둔다(39.3절 4 — Tryout Engine이 같은 프레임에 받는다).
        frame->assetSource->Tick();
        // 달라진 메시·조명 자료를 다시 읽는다(Ignis 14.9.10절 — 등록부 갱신은 그리기 앞이다).
        frame->lightingValidity->Tick();
        // viewport 에셋을 거둔다(37.13절 4 — 편집 World 컴포넌트의 로드 통지가 World 서비스·Tryout
        // 앞에서 돈다).
        frame->sceneConnection->PumpAssets();
        const double seconds = static_cast<double>(platform::MonotonicTicks()) /
                               static_cast<double>(platform::MonotonicTickFrequency());
        // 썸네일은 이 프레임의 색인과 로드 상태로 읽고 만든다(52.4절).
        frame->thumbnails->Tick(seconds);
        // 소스 감시와 지연 뒤 다시 쓰기다(34장 STD173 — 단조 초). 저장 compile은 Tryout보다 먼저
        // 돈다(끝난 compile의 반영·Play 대기 판정을 같은 프레임에 한다 — ScriptRuntime 35장
        // 32.98절 c-D2). 다시 빌드 창보다도 먼저다(창이 취소한 compile의 끝을 같은 프레임에 본다 —
        // b-D7).
        frame->sparks->Tick(seconds);
        frame->sparksSave->Tick(seconds);
        // Tryout이 없을 때도 붙은 디버거에 답한다.
        frame->sparksDebug->Tick();
        // 끝난 저장 compile의 편집 World reload와 적용 구간이다(32.128절 b-D5·b-D6 — 저장 compile
        // 바로 뒤, 같은 프레임에 반영한다).
        frame->sparksEdit->Tick(&frame->levels->Session(), frame->sparksSave);
        // Visual Studio 대기 열기다(ScriptRuntime 36장 32.125절 d2-D2 — 같은 단조 초).
        frame->sourceCode->Tick(seconds);
        // 저장 compile이 꺼지면(프로젝트 폴더가 지워짐) 명령 항목 툴팁이 사유로 바뀐다(c2-D4).
        frame->sparksCommands->Refresh();
        // 편집 World 서비스의 프레임 처리다(40장 40.19절 3 — UE ULandscapeSubsystem::Tick의
        // TickLayers). Tryout 앞이라 Play를 시작하는 프레임에도 먼저 끝나고, Tryout 세션 중에는
        // 돌지 않는다(UE GEditor->PlayWorld == nullptr일 때만).
        if (frame->tryout->HasSession()) {
            frame->worldServices->Suspend();
        } else {
            frame->worldServices->Tick();
        }

        frame->tryout->Tick();
        // 조명 굽기를 잇고 앞 프레임까지 센 다시 구울 물체 수를 알린다(Ignis 14.16.7절). Tryout
        // 뒤라 이 프레임에 시작한 Tryout을 안다.
        frame->lightBake->Tick();
        frame->unbuiltLighting->Tick();
        frame->lightingViews->Tick();
        frame->lightingSettingsNotice->Tick();
        // 앞 프레임까지 지은 navmesh의 진행과 알림이다(Docs/Design/Navigation 15.7절).
        frame->navigationBuild->Tick(seconds);
        // 기능 모듈의 프레임 일이다(사운드 미리듣기 등 — Docs/Design/AudioSystem 3.60.5절).
        frame->extensions->TickFrameExtensions();
        frame->progress->SyncWindow();
        frame->assetEditors->Tick();
        if (frame->rebuild != nullptr) {
            frame->rebuild->Tick();
        }

        frame->restore->Tick();
        // 복구 결정이 끝나면 미룬 시작 레벨을 연다(38장 세부 1 — 복구가 레벨을 열었으면 건너뛴다).
        if (frame->startup->IsWaiting() && frame->restore->IsSettled()) {
            frame->startup->Resume();
        }

        frame->startup->Tick();
        // 앞 탭에 딸린 메뉴 막대·초점과 Home 화면이다(43.4.4절).
        frame->majorTabs->Tick();

        if (frame->autosave != nullptr) {
            // 바쁨은 모달 창·진행 창·열린 메뉴다(32장 STD142). 열린 메뉴는 창 트리를 돌므로
            // 마감이 된 프레임에만 묻는다(개정 7 — UE AnyMenusVisible).
            const DateTime now = DateTime::UtcNow();
            const bool busy = frame->windows->ActiveModalWindow() != nullptr ||
                              frame->progress->OpenedWindow() != nullptr ||
                              (frame->autosave->IsDue(now) && frame->windows->AnyMenusOpen());
            frame->autosave->Tick(now, busy);
        }

        // 이 프레임의 다른 일이 에셋을 모두 놓은 뒤에 거둔다(AssetSystem 7.1절 30).
        frame->packageReclaim->Tick(seconds);
        if (frame->captures != nullptr) {
            frame->captures->Tick(*frame->windows);
        }
    }));
    // 막는 작업의 모달 프레임(진행 보고 UI 펌프)은 진행 창 여닫기만 한다 — 위 프레임 일(창 Tick·
    // 소스 감시·자동 저장)이 막는 작업 안에서 재진입하지 않게(28장 28.5절 6).
    windows.SetModalFrameUpdate(
        Delegate<void()>::CreateLambda([frame]() noexcept { frame->progress->SyncWindow(); }));
    // 장면 프레임은 배치 뒤·UI 제출 앞에 보낸다(37장 STD199 — live resize 바로 그리기 포함, 모달
    // 프레임 제외). 서비스는 창 집합보다 오래 산다(RunShell).
    // 편집 World의 프레임 끝 갱신(미룬 편집 효과·시스템 상태 다시 보내기)이 그 바로 앞이다(37.14절
    // 4b STD232 — UE도 편집 World Tick 뒤 viewport를 그린다). 같은 프레임 입력의 편집과 앞선 프레임
    // 갱신의 메시 로드 통지가 이번 장면에 실린다. 그 사이에 구운 조명이 아직 맞는지 다시 물어, 고친
    // 광원이 닿는 물체가 같은 프레임에 라이트맵을 놓는다(Ignis 14.9.10절).
    // 편집 World 시계는 hook 사이의 실제 시간만큼 흐른다(37.18절 STD278 — UE LEVELTICK_TimeOnly).
    // 다시 구울 물체는 유효성을 물은 바로 뒤에 센다(Ignis 14.16.7절).
    // 첫 hook은 0이고, 긴 멈춤 뒤의 큰 값은 World 게임 프레임 시간 최대가 view delta를 자른다.
    // 갱신 대상이다(포인터가 많아 delegate 안에 직접 담지 않는다 — 이 함수가 끝날 때까지 산다).
    struct PreDrawTargets {
        ShellSceneRendering* sceneRendering;
        EditorLevelSession* levelSession;
        ShellLightingValidity* lightingValidity;
        ShellUnbuiltLighting* unbuiltLighting;
        ShellLightingViewFeed* lightingViews;
        // 편집 World가 navmesh를 짓기 전에 설정을 넘긴다(Docs/Design/Navigation 15.7절).
        ShellNavigationBuild* navigationBuild;
        // Tryout이 도는 동안 편집 World의 prefab 인스턴스를 바꾸지 않는다.
        const ShellTryout* tryout;
        // 열린 에셋 미리보기 World도 같은 자리에서 갱신한다(48장 48.4절 2).
        ShellPreviewWorlds* previewWorlds;
        // 텍스처 미리보기는 장면 프레임 다음이다(TextureEditor 7.2절).
        ShellTexturePreview* texturePreview;
        // 앞 hook의 시각이다(ns, 0 = 아직 없음).
        uint64 lastFrame = 0;
    };
    PreDrawTargets preDrawTargets{.sceneRendering = &scenes,
                                  .levelSession = &levels.Session(),
                                  .lightingValidity = &lightingValidity,
                                  .unbuiltLighting = &unbuiltLighting,
                                  .lightingViews = &lightingViews,
                                  .navigationBuild = &navigationBuild,
                                  .tryout = &tryout,
                                  .previewWorlds = &previewWorlds,
                                  .texturePreview = &textures};
    PreDrawTargets* preDraw = &preDrawTargets;
    windows.SetPreDrawUpdate(Delegate<void()>::CreateLambda([preDraw]() noexcept {
        const uint64 now = platform::MonotonicNanoseconds();
        const double frameSeconds =
            preDraw->lastFrame == 0
                ? 0.0
                : static_cast<double>(now - preDraw->lastFrame) * NanosecondsToSeconds;
        preDraw->lastFrame = now;
        preDraw->sceneRendering->BeginWorldFrame();
        preDraw->navigationBuild->PrepareWorldFrame();
        preDraw->levelSession->SetPrefabRebasePaused(preDraw->tryout->IsTryoutInProgress());
        preDraw->levelSession->UpdateWorldFrame(frameSeconds);
        preDraw->lightingValidity->UpdateWorld(preDraw->levelSession->GetWorld());
        preDraw->unbuiltLighting->Update(preDraw->lightingValidity->Provider());
        preDraw->lightingViews->Update(preDraw->lightingValidity->Provider());
        preDraw->previewWorlds->UpdateFrames(frameSeconds);
        preDraw->sceneRendering->Frame();
        preDraw->texturePreview->Frame();
    }));
    ROCKS_ON_SCOPE_EXIT {
        progress.DetachWindows();
    };
    // 주 창 닫기는 물음 사슬(에셋 창 → 레벨 → Save Content)을 거친다(UE
    // FMainFrameHandler::CanCloseEditor). 닫기를 받아들이면 다음 홈 화면의 타일 그림을 찍는다
    // (43.4.5절 2). 떠 있는 창의 viewport는 Run이 끝나면서 닫히므로 여기가 마지막 자리다(UE
    // ShutDownEditor도 창을 부수기 전에 찍는다).
    struct ClosingShell {
        ShellExitPrompts& exits;
        Allocator& allocator;
        const String& descriptor;
        ProjectScreenshotParts screenshot;

        bool Close() noexcept {
            if (!exits.RequestExit()) {
                return false;
            }

            if (auto saved = SaveProjectScreenshot(allocator, descriptor.View(), screenshot);
                !saved) {
                Log::Warning(LogEditorFramework,
                             "The project thumbnail could not be saved ({Error})",
                             ErrorCodeName(saved.Error()));
            }

            return true;
        }
    };

    ClosingShell closing{.exits = exits,
                         .allocator = allocator,
                         .descriptor = currentDescriptor,
                         .screenshot = {.files = platform::PhysicalFileSystem(),
                                        .levels = levels,
                                        .extensions = extensions,
                                        .scenes = scenes,
                                        .renderer = renderer}};
    windows.SetCloseGuard(Delegate<bool()>::CreateRaw(&closing, &ClosingShell::Close));
    // 창 집합이 부서지기 전에 레벨 재료가 창을 놓는다(제목·대화상자 대상).
    ROCKS_ON_SCOPE_EXIT {
        levels.DetachWindow();
    };
    windows.SetWindowImages(windowIcons.Images(), eyeDropperCursor.Images(),
                            ui::EyeDropperCursorHotspot);
    // 주 메뉴 막대는 창 조립 때 등록부에서 짓는다(제목 막대 왼쪽 — 25장 STD80). 창 집합보다 나중에
    // 만들어 먼저 부순다(막대가 쥔 메뉴 문맥이 창의 Application을 가리킨다). self-test가 막대를
    // 본다.
    // Element Tree 명령 목록·본체 약한 참조다(28장 STD105). 메뉴 막대가 목록을 가리키므로 막대보다
    // 먼저 만든다.
    ShellElementTree elementTree;
    // 주 메뉴 Select(LevelEditor)가 찾는 레벨 편집 문맥이다(36장 36.3절 18 — 툴바와 같은 값).
    // 막대가 가리키므로 막대보다 먼저 만든다. 에셋 칸은 PanelContext와 같은 값이다(36장 36.3절 24
    // 문맥 채우기 — 도형 놓기가 색인을 쓴다).
    LevelEditorMenuContext levelMenuContext{.levels = &levels.Session(),
                                            .types = &assets.Types(),
                                            .settings = args.settings,
                                            .tryout = &tryout,
                                            .assets = &assets.Session(),
                                            .browsing = &assetBrowsing,
                                            .kinds = &kinds,
                                            .sparks = &sparksProject,
                                            .sourceCode = &sourceCode,
                                            .notifications = &notifications,
                                            .window = content.Value().root.Get(),
                                            .shaper = shaper.Value()};
    ShellMenuBar menuBar(allocator, menus, makeLabel);
    // Home 탭이 앞일 때의 막대다(43.4.4절 STD394 — 명령 항목이 없어 명령 목록을 받지 않는다).
    ShellMenuBar homeMenuBar(allocator, menus, makeLabel);
    // 막대 메뉴의 명령 항목(Save Current Level)이 찾을 창 단위 목록이다(26장 STD89).
    Result<void> menuCommands = menuBar.AddCommands(*levels.MainFrameCommands());
    if (menuCommands) {
        menuCommands = menuBar.AddCommands(*levels.GenericCommands());
    }

    if (menuCommands) {
        menuCommands = MakeElementTreeCommands(allocator, shellCommands.MainFrame(),
                                               commands.Bindings(), panels, elementTree);
    }

    if (menuCommands) {
        menuCommands = menuBar.AddCommands(*elementTree.commands);
    }

    if (menuCommands) {
        menuCommands = menuBar.AddMenuContext(levelMenuContext);
    }

    if (!menuCommands) {
        Log::Error(LogEditorFramework, "The main menu command lists could not be set ({Error})",
                   ErrorCodeName(menuCommands.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    // 메뉴 factory가 쥐는 재료다(묶음 하나의 주소로 잡는다 — Delegate inline 크기).
    struct MenuParts {
        ShellMenus& menus;
        ShellMenuBar& bar;
        ShellMenuBar& homeBar;
        ShellLevels& levels;
        ShellTryout& tryout;
        ShellSparksCommands& sparksCommands;
        ShellElementTree& elementTree;
        ShellMajorTabs& majorTabs;
        // 레벨 탭 내용이다(레벨 단축키의 범위).
        SharedPtr<ui::Element> level;
    };
    MenuParts menuParts{.menus = shellMenus,
                        .bar = menuBar,
                        .homeBar = homeMenuBar,
                        .levels = levels,
                        .tryout = tryout,
                        .sparksCommands = sparksCommands,
                        .elementTree = elementTree,
                        .majorTabs = majorTabs,
                        .level = content.Value().level};
    windows.SetLargeAppIcon(true);
    windows.SetMainMenu(ui::UiWindowSet::MainMenuFactory::CreateLambda(
        [&menuParts](ui::Application& app,
                     platform::Window& owner) noexcept -> Result<SharedPtr<ui::Element>> {
            MenuParts& parts = menuParts;
            parts.menus.AttachWindow(owner);
            // 레벨 명령(Ctrl+S·Ctrl+Z·Ctrl+Y)은 주 창의 창 단위 명령이다.
            if (auto attached = parts.levels.AttachCommands(app, parts.level); !attached) {
                Log::Error(LogEditorFramework, "The level commands could not be attached ({Error})",
                           ErrorCodeName(attached.Error()));
                return Result<SharedPtr<ui::Element>>::Failure(attached.Error());
            }

            // Tryout Play(Alt+P)·Stop(Esc)도 주 창의 창 단위 명령이다(35.13절 1).
            if (auto attached = parts.tryout.AttachCommands(app, parts.level); !attached) {
                Log::Error(LogEditorFramework,
                           "The Tryout commands could not be attached ({Error})",
                           ErrorCodeName(attached.Error()));
                return Result<SharedPtr<ui::Element>>::Failure(attached.Error());
            }

            // Compile Sparks Scripts(Ctrl+Alt+F11)도 주 창의 창 단위
            // 명령이다(ScriptRuntime 32.121절 c2-D4).
            if (auto attached = parts.sparksCommands.AttachCommands(app, parts.level); !attached) {
                Log::Error(LogEditorFramework,
                           "The Sparks commands could not be attached ({Error})",
                           ErrorCodeName(attached.Error()));
                return Result<SharedPtr<ui::Element>>::Failure(attached.Error());
            }

            // Open Element Tree(Ctrl+Shift+W)도 주 창의 창 단위 명령이다(28.5절 7).
            if (auto attached = app.AddWindowCommands(parts.elementTree.commands); !attached) {
                Log::Error(LogEditorFramework,
                           "The Element Tree command could not be attached ({Error})",
                           ErrorCodeName(attached.Error()));
                return Result<SharedPtr<ui::Element>>::Failure(attached.Error());
            }

            // 막대의 가속키(Alt+글자)는 짓는 차례와 상관없이 같은 키의 명령 뒤에 받는다(UiToolkit
            // 33.21절 3).
            auto built = parts.majorTabs.BuildMenuBars(app, parts.bar, parts.homeBar);
            if (!built) {
                Log::Error(LogEditorFramework, "The main menu could not be built ({Error})",
                           ErrorCodeName(built.Error()));
            }

            return built;
        }));

    platform::WindowDesc desc;
    desc.title = ShellTitle.Source();
    desc.width = headless ? ShellHeadlessWidth : ShellWidth;
    desc.height = headless ? ShellHeadlessHeight : ShellHeight;
    desc.centerInWorkArea = true;
    desc.initiallyMaximized = !headless;
    // 사람 없는 실행과 시작 화면이 있는 실행은 숨긴 채 만든다(시작 화면은 첫 프레임 뒤 넘긴다).
    const bool splash = args.splash != nullptr;
    desc.visible = !headless && !splash;
    desc.icons = windowIcons.Images();
    // 에디터처럼 OS 테두리 없이 제목 막대·창 버튼을 직접 그린다(UI 툴킷 9.1절 UW7b). 못 쓰는
    // 플랫폼은 OS 테두리로 연다.
    desc.frame = platform::WindowFrame::Custom;
    auto window = platform::Window::Create(allocator, desc);
    if (!window && window.Error() == ErrorCode::Unsupported) {
        desc.frame = platform::WindowFrame::System;
        window = platform::Window::Create(allocator, desc);
    }

    if (!window) {
        Log::Error(LogEditorFramework, "The main window could not be created ({Error})",
                   ErrorCodeName(window.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    auto primary = windows.Add(Move(window.Value()), content.Value().root, ShellTitle);
    if (!primary) {
        Log::Error(LogEditorFramework, "The main window could not be assembled ({Error})",
                   ErrorCodeName(primary.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    majorTabs.SetApplication(&primary.Value()->App());
    ROCKS_ON_SCOPE_EXIT {
        majorTabs.ReleaseMenuBars();
        majorTabs.SetApplication(nullptr);
    };
    levels.AttachWindow(windows, *primary.Value(), content.Value().root);
    saveContent.AttachWindow(content.Value().root);
    unsavedWork.AttachWindow(content.Value().root);
    sparksRetire.AttachWindow(content.Value().root);
    ROCKS_ON_SCOPE_EXIT {
        sparksRetire.DetachWindow();
    };
    about.AttachWindow(content.Value().root);
    ROCKS_ON_SCOPE_EXIT {
        about.DetachWindow();
    };
    missingObjects.AttachWindow(content.Value().root);
    ROCKS_ON_SCOPE_EXIT {
        missingObjects.DetachWindow();
    };
    lightingSettingsNotice.AttachWindow(content.Value().root);
    ROCKS_ON_SCOPE_EXIT {
        lightingSettingsNotice.DetachWindow();
    };
    exits.AttachWindow(*primary.Value());
    ROCKS_ON_SCOPE_EXIT {
        exits.DetachWindow();
        unsavedWork.DetachWindow();
        missingReferences.CloseQuestion();
        saveContent.DetachWindow();
    };
    projectSwitch.AttachWindow(*primary.Value());
    restoreWindow.Attach(*content.Value().root);
    ROCKS_ON_SCOPE_EXIT {
        restoreWindow.Detach();
    };
    if (auto attached = projectsWindow.Attach(windows, *primary.Value()); !attached) {
        Log::Error(LogEditorFramework, "The Open Project window could not be attached ({Error})",
                   ErrorCodeName(attached.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    ROCKS_ON_SCOPE_EXIT {
        projectsWindow.Detach();
    };
    // 상태 표시줄 도구 막대다(ScriptRuntime 36장 32.121절 c2-D6 — 상태 글과 진행 영역 사이, 등록부
    // 메뉴 Shell.StatusBar.ToolBar). 창 집합보다 나중에 만들어 먼저 부순다. 에셋 편집기 창도 같은
    // 메뉴로 상태 표시줄 도구 막대를 지으므로 host Attach보다 먼저 등록하고 Detach 뒤에 놓는다
    // (MaterialEditor 5.7절 ME1b2b 세부 7).
    ShellStatusBarToolBar statusToolBar(allocator, menus, shaper.Value());
    Result<void> statusToolBarReady = statusToolBar.Register();
    if (statusToolBarReady) {
        statusToolBarReady =
            statusToolBar.Build(primary.Value()->App(), content.Value().statusToolBar);
    }

    if (!statusToolBarReady) {
        Log::Error(LogEditorFramework, "The status bar tool bar could not be built ({Error})",
                   ErrorCodeName(statusToolBarReady.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    // 독 탭을 창 밖으로 띄우고 창 사이로 옮긴다(UI 툴킷 33.6·33.24절). 집합보다 먼저, 에셋 편집기
    // 창을 뗀 뒤에 부서진다.
    ui::DockWindowController docks(allocator, windows);
    if (auto attached = docks.Attach(*primary.Value(), content.Value().area); !attached) {
        Log::Error(LogEditorFramework, "The dock window controller could not attach ({Error})",
                   ErrorCodeName(attached.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    // 창 오른쪽의 옆 칸이다(20.13절). 에셋 창이 자기 옆 칸을 더하고 빼므로 에셋 창보다 먼저 만들어
    // 나중에 부순다. 처음 더한 주 창이 되살린 패널과 닫힌 창의 패널을 받는다.
    ShellSideDrawer sideDrawer(allocator, panels, extensions, shellCommands.MainFrame(),
                               commands.Bindings(), shaper.Value());
    const ui::UiWindow* mainWindow = primary.Value();
    if (auto added =
            sideDrawer.AddWindow({.app = &primary.Value()->App(),
                                  .area = content.Value().side,
                                  .scope = content.Value().level,
                                  .reveal = showLevel(),
                                  .title = Delegate<Text()>::CreateLambda([mainWindow]() noexcept {
                                      return mainWindow->Title().Clone();
                                  })});
        !added) {
        Log::Error(LogEditorFramework, "The side panel could not be set up ({Error})",
                   ErrorCodeName(added.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    if (!headless && args.settings != nullptr) {
        sideDrawer.AttachSettings(*args.settings);
    }

    panels.SetSideHost(&sideDrawer);
    ROCKS_ON_SCOPE_EXIT {
        panels.SetSideHost(nullptr);
    };

    // 에셋 편집 세션이 시작되지 않았으면 일반 에셋 창은 없다(대체 여는 쪽 없음 — 원인은 앞 Error).
    if (assetEditing.IsStarted()) {
        if (auto attached =
                assetEditors.Attach(windows, *primary.Value(), content.Value().root, kinds,
                                    {.resources = &resources,
                                     .progress = &progress,
                                     .panels = &panels,
                                     .mainFrame = &shellCommands.MainFrame(),
                                     .mainFrameCommands = levels.MainFrameCommands(),
                                     .console = &console,
                                     .docks = &docks,
                                     .side = &sideDrawer});
            !attached) {
            Log::Error(LogEditorFramework,
                       "The asset windows could not be attached ({Error}); assets without an "
                       "editor cannot open",
                       ErrorCodeName(attached.Error()));
        } else {
            exits.SetAssetEditors(&assetEditors);
        }
    }

    ROCKS_ON_SCOPE_EXIT {
        exits.SetAssetEditors(nullptr);
        assetEditors.Detach();
    };
    // 주 창 입력은 자동 저장의 조작이다(32장 세부 4 — 소비하지 않는다). 다른 전처리기가 소비하기
    // 전에 모든 입력을 보도록 Overlay 구간이다(UiToolkit 48.4절). 주 창 Application이 자동 저장보다
    // 먼저 부서진다.
    if (shellAutosave != nullptr) {
        auto preprocessor = primary.Value()->App().AddInputPreprocessor(
            ui::Application::InputPreprocessor::CreateLambda(
                [shellAutosave](const ui::InputPreview&) noexcept {
                    shellAutosave->NoteInteraction(DateTime::UtcNow());
                    return false;
                }),
            {.stage = ui::InputPreprocessorStage::Overlay});
        if (!preprocessor) {
            Log::Warning(LogEditorFramework,
                         "The autosave input watch could not be added ({Error}); autosave does not "
                         "wait for user input",
                         ErrorCodeName(preprocessor.Error()));
        }
    }

    ROCKS_ON_SCOPE_EXIT {
        projectSwitch.DetachWindow();
    };
    if (rebuildWindow) {
        rebuildWindow->Attach(*content.Value().root, *primary.Value(),
                              content.Value().statusText.Get());
    }

    // 조명 결과에서 레벨 설정 때문에 난 줄은 World Settings 창을 연다(Docs/Design/Ignis 14.16.7절).
    lightingResults.SetWorldSettingsOpener(Delegate<void()>::CreateLambda([&panels]() noexcept {
        if (auto opened = panels.Open(ShellWorldSettingsPanelId); !opened) {
            Log::Warning(LogEditorFramework, "World Settings could not be opened ({Error})",
                         ErrorCodeName(opened.Error()));
        }
    }));
    ROCKS_ON_SCOPE_EXIT {
        lightingResults.SetWorldSettingsOpener({});
    };

    // 주 창 알림 목록을 달고 셸 알림 서비스에 붙인다(27장 STD92·STD94 — Show Log는 Output Log
    // 패널을 연다). 등록부보다 먼저 뗀다.
    primary.Value()->App().SetNotificationList(content.Value().notifications);
    notifications.Attach(content.Value().notifications,
                         EditorNotifications::ShowLogAction::CreateLambda([&panels]() noexcept {
                             if (auto opened = panels.Open(ShellOutputLogPanelId); !opened) {
                                 Log::Warning(LogEditorFramework,
                                              "Show Log could not open the Output Log ({Error})",
                                              ErrorCodeName(opened.Error()));
                             }
                         }));
    notifications.SetMessageLogs(&messageLogs);
    ROCKS_ON_SCOPE_EXIT {
        notifications.Detach();
    };

    // 에디터 에셋 소스를 시작한다(39.3절 4 ES4a — 알림 서비스가 붙은 뒤, 루프 전. Tryout Play는
    // 루프 안에서만 일어나 소스가 먼저 선다). 실패해도 셸은 계속 뜬다(STD215 — 알림과 Error 로그).
    // Sparks 클래스가 든 레벨과 prefab은 Tryout과 같은 프로그램으로 쿠킹한다(ScriptRuntime 54.6절).
    assetSource.Start(args.settings, args.graphicsBackend, plugins, tryoutScripts);
    // viewport 장면 재료는 소스 바로 뒤, 레벨이 열리기 전에 선다(37.13절 1 — 시작·복구 레벨은
    // 루프 안에서 열린다).
    sceneConnection.Start(assetSource, levels.Session());
    // 저장·재임포트로 바뀐 에셋을 viewport가 새 판으로 바꾼다(49.6절).
    ShellAssetRefresh assetRefresh(allocator, assets.Session().Service().Index(), assets.Events(),
                                   ShellAssetRefresh::Refresh::CreateLambda(
                                       [manager = sceneConnection.Manager(), edits = &unsavedEdits](
                                           Span<const AssetId> changed) noexcept {
                                           // 저장한 에셋은 편집본이 아니라 저장된 파일로 다시
                                           // 읽는다(50.3절).
                                           edits->ForgetSaved(changed);
                                           return manager->RefreshAssets(changed);
                                       }));
    if (sceneConnection.IsRunning()) {
        assetRefresh.Start();
        unsavedEdits.Start();
    }

    // 프레임 밖에서 장면을 한 걸음 진행할 때(저장 직전의 grass map) 할 에셋 일이다(55.3.1절).
    // 저장하지 않은 편집본을 쓰거나 떼는 일은 여기서 하지 않는다: 저장하는 도중일 수 있다.
    struct SceneContentTargets {
        ShellAssetSource* source;
        ShellSceneConnection* connection;
        ShellAssetRefresh* refresh;
        const ShellUnsavedEdits* edits;
    } contentTargets{&assetSource, &sceneConnection, &assetRefresh, &unsavedEdits};
    const SceneContentTargets* contentAssets = &contentTargets;
    scenes.SetAssetUpdate(
        ShellSceneRendering::AssetUpdate::CreateLambda([contentAssets]() noexcept {
            contentAssets->refresh->Update();
            contentAssets->source->Tick();
            contentAssets->connection->PumpAssets();
        }),
        ShellSceneRendering::ContentQuery::CreateLambda([contentAssets]() noexcept {
            const AssetManager* manager = contentAssets->connection->Manager();
            if (contentAssets->refresh->IsPending() || contentAssets->edits->HasPendingWork()) {
                return ShellSceneContent::Outdated;
            }

            return manager != nullptr && manager->PendingRefreshes() != 0
                       ? ShellSceneContent::Updating
                       : ShellSceneContent::Current;
        }));
    ROCKS_ON_SCOPE_EXIT {
        scenes.SetAssetUpdate({}, {});
    };

    unsavedEditsView.SetAssetRefresh(&assetRefresh);
    ROCKS_ON_SCOPE_EXIT {
        unsavedEditsView.SetAssetRefresh(nullptr);
    };

    // 편집 World의 Sparks 프로그램은 Tryout과 같은 목록이다(32.128절 b-D1). viewport AssetManager가
    // 선 뒤이고 첫 레벨이 열리기 전이다(시작 레벨·자동 저장 복구는 프레임 루프). 알림 서비스가 붙은
    // 뒤라 프로그램 읽기 실패도 알림으로 보인다(51장 ea-D5). 레벨·prefab 사본의 임시
    // Registry는 셸 TypeRegistry에 거는 binder가 같은 프로그램으로 묶는다(ScriptRuntime 54.3절 —
    // 셸 타입·태그 사전·설정 문맥).
    sparksEditScripts.Start(
        tryoutScripts, assets.Session().Layout(), plugins,
        {.manager = sceneConnection.Manager(), .lookup = &sparksAssetLookup},
        {.types = &assets.Types(), .tags = shellTags.Dictionary(), .settings = args.settings});
    shellTags.NotifyIfFailed(notifications);
    assets.WorldSettingsClass().NotifyIfFailed(notifications);

    // 번역 파일 거부를 알림으로 보인다(Localization 8.3절 "화면 알림", LZ3f2). 에디터 UI
    // 서비스(엔진 번역)와 게임 미리보기 서비스(엔진·프로젝트 번역 — 8.4절 LZ3f3) 모두다. 알림
    // 서비스보다 먼저 부서진다.
    ShellTranslationNotices translationNotices(allocator, notifications);
    ShellTranslationNotices previewTranslationNotices(allocator, notifications);
    const auto attachTranslationNotices = [](ShellTranslationNotices& notices,
                                             TextService* service) noexcept {
        if (service == nullptr) {
            return;
        }

        if (auto attached = notices.Attach(*service); !attached) {
            Log::Warning(LogEditorFramework,
                         "Translation file notices could not attach ({Error}); rejected "
                         "translation files are only logged",
                         ErrorCodeName(attached.Error()));
        }
    };
    attachTranslationNotices(translationNotices, args.textService);
    attachTranslationNotices(previewTranslationNotices, args.previewTextService);
    // 설정 화면의 에디터 UI 언어·미리보기 게임 언어 후보(8.4절 LZ5e2·LZ5e5a3)다. 패널보다 먼저
    // 만들어 나중에 부서진다.
    const ShellCultureOptionSources cultureOptions(args.textService, args.previewTextService);

    // 패널 창 자리다(20.12절 STD167 — 배치에 자리가 없는 패널은 새 창). 기본 배치·저장 배치를 만든
    // 뒤에 단다(기본 배치를 여는 동안은 독 영역 첫 묶음이 대체 자리다). 확장 끊기(Detach — 떠 있는
    // 창의 확장 패널도 닫는다)가 끝난 뒤에 뗀다.
    ShellPanelWindows panelWindows(docks, *primary.Value());
    ROCKS_ON_SCOPE_EXIT {
        panels.SetWindowHost(nullptr);
    };

    if (auto registered = RegisterShellPanels(panels, makeLabel, resources, outputLog, extensions);
        !registered) {
        return ExitCode(ShellExit::WindowFailed);
    }

    // Keyboard Shortcuts 패널이다(26.5절 6 — 기본 배치에 열지 않는다, Window 메뉴에 든다).
    ShellKeyboardShortcuts shortcuts;
    if (auto registered = RegisterShellKeyboardShortcuts(panels, commands, shortcuts);
        !registered) {
        return ExitCode(ShellExit::WindowFailed);
    }

    if (auto mapped = MapKeyboardShortcutsCommand(*levels.MainFrameCommands(), panels); !mapped) {
        Log::Error(LogEditorFramework, "Keyboard Shortcuts could not be mapped ({Error})",
                   ErrorCodeName(mapped.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    ROCKS_ON_SCOPE_EXIT {
        (void)levels.MainFrameCommands()->Unmap(MainFrameKeyboardShortcutsCommand);
    };

    if (auto mapped = shellMenus.MapFullscreenCommand(*levels.MainFrameCommands()); !mapped) {
        Log::Error(LogEditorFramework, "Enable Fullscreen could not be mapped ({Error})",
                   ErrorCodeName(mapped.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    ROCKS_ON_SCOPE_EXIT {
        (void)levels.MainFrameCommands()->Unmap(MainFrameToggleFullscreenCommand);
    };

    // Element Tree 패널이다(28장 STD105 — 기본 배치에 열지 않는다, Window 메뉴에 든다).
    if (auto registered = RegisterShellElementTree(panels, windows, elementTree); !registered) {
        return ExitCode(ShellExit::WindowFailed);
    }

    // Message Log 패널이다(ScriptRuntime 32.126절 d3-D5 — 기본 배치에 열지 않는다, Window 메뉴·
    // 알림 링크로 연다). 보이기 동작은 패널 등록부를 잡으므로 등록부보다 먼저 뗀다.
    if (auto registered = RegisterShellMessageLog(panels, messageLogs); !registered) {
        return ExitCode(ShellExit::WindowFailed);
    }

    ROCKS_ON_SCOPE_EXIT {
        messageLogs.SetShowAction(MessageLogRegistry::ShowAction());
    };

    // 주 툴바다(20.11절 STD164 — 독 영역 위 고정 줄, 등록부 메뉴 Shell.MainToolBar·Settings). 창
    // 집합보다 나중에 만들어 먼저 부순다(다시 짓기 예약이 주 창 Application을 쓴다).
    ShellToolBar toolBar(allocator, menus, levels, tryout, assetBrowsing, shaper.Value(),
                         levelMenuContext);
    // 스크립트가 멈춰 있는 동안 누를 수 있는 Resume·Stop이 이 툴바에 있다.
    sparksDebug.SetToolBar(&toolBar);
    ROCKS_ON_SCOPE_EXIT {
        sparksDebug.SetToolBar(nullptr);
    };
    Result<void> toolBarReady = toolBar.Register();
    if (toolBarReady) {
        toolBarReady = toolBar.Build(primary.Value()->App(), content.Value().toolBar);
    }

    if (!toolBarReady) {
        Log::Error(LogEditorFramework, "The main tool bar could not be built ({Error})",
                   ErrorCodeName(toolBarReady.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    // 상태 표시줄 서랍이다(20.10절 STD163 — Output Log는 셸 서랍, Content Drawer는 Asset Browser
    // 확장 서랍). 확장 등록부가 끊기(Detach) 전에 만들어 나중에 부순다 — 부술 때 서랍 내용(모듈
    // 코드)·에셋 찾아가기 대체·창 명령을 놓는다.
    ShellDrawers drawers(allocator, content.Value().drawers, panels, &assetBrowsing,
                         shaper.Value());
    if (auto added = drawers.AddOutputLog(ShellOutputLogPanelId, &console); !added) {
        Log::Error(LogEditorFramework, "The Output Log drawer could not be added ({Error})",
                   ErrorCodeName(added.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    if (auto attached = drawers.AttachCommands(primary.Value()->App(), shellCommands.MainFrame(),
                                               commands.Bindings(), content.Value().level);
        !attached) {
        Log::Error(LogEditorFramework, "The drawer commands could not be attached ({Error})",
                   ErrorCodeName(attached.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    // 기능 모듈의 확장 패널을 올리고 기본 배치 자리에 연다(셸 패널 뒤 — 22.4절 3). 확장 서랍은
    // 상태 표시줄에 단다. 등록부·서랍보다 먼저 끊는다.
    drawers.SetAreaRevealer(showLevel());
    extensions.Attach(panels, &drawers);
    extensions.AttachWindowCommands(primary.Value()->App(), content.Value().level);
    // 편집기 모듈이 Shutdown에서 자기 그래프 세션을 닫을 기반이다(MaterialEditor 5.8절 ME1c 세부 8
    // — 확장 Detach가 비운다, 셸 그래프 편집 기반이 부서지기 전).
    extensions.AttachGraphEditing(assetEditing.Graphs());
    // 편집기 모듈의 종류 만드는 함수가 새 에셋을 만들 세션이다(MaterialEditor 5.8절 ME1d 세부 1 —
    // 확장 Detach가 비운다).
    extensions.AttachAssetSession(&assets.Session());
    // 기능 모듈이 자기 Engine을 만들 때 쓸 셸 설정과 태그 사전이다(확장 Detach가 비운다).
    extensions.AttachEngineContext({.settings = args.settings, .tags = shellTags.Dictionary()});
    // 설정 화면 Restart Now가 부르는 재시작이다(31장 세부 14 c3 — 저장 물음 뒤 같은 인자로).
    ShellProjectSwitch* switcher = &projectSwitch;
    extensions.AttachRestart(ShellExtensions::RestartAction::CreateLambda(
        [switcher]() noexcept { return switcher->Restart(); }));
    ShellSideDrawer* side = &sideDrawer;
    ROCKS_ON_SCOPE_EXIT {
        // 끝나며 닫히는 패널을 사용자가 닫은 것으로 남기지 않는다.
        side->StopSaving();
        extensions.Detach();
    };

    // 기본 배치를 떠 두고(Reset Layout) 저장 배치를 적용한다. 없거나 거부면 기본 배치가
    // 남는다(원인은 LayoutFile이 남긴다).
    if (auto captured = layout.CaptureDefault(); !captured) {
        Log::Error(LogEditorFramework, "The default panel layout could not be captured ({Error})",
                   ErrorCodeName(captured.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    if (auto restored = layout.RestoreSaved(); !restored) {
        Log::Error(LogEditorFramework, "The saved panel layout could not be restored ({Error})",
                   ErrorCodeName(restored.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    // Save Layout이 열린 채 저장한 transient 패널(편집 모드)은 처음 상태로 닫는다(51장 51.7절).
    extensions.CloseTransientPanels();
    panels.SetWindowHost(&panelWindows);
    // 옆 칸은 독 배치에 들지 않는다. 배치가 선 뒤에 지난 실행의 패널을 연다(20.13절 7).
    sideDrawer.Restore();

    if (headless && !args.startupLevel.IsEmpty()) {
        Log::Warning(LogEditorFramework, "The startup level option is ignored ({Reason})",
                     args.selfTest ? StringView("self-test") : StringView("snapshot"));
    }

    if (args.selfTest && selfTestPlan != nullptr) {
        return RunShellSelfTest(
            allocator, windows, *primary.Value(), content.Value(), panels, layout, outputLog,
            args.logs, menuBar, menus, extensions, assets, levels, commands, shortcuts,
            notifications, fileNotices, progress, elementTree, recent, projectSwitch,
            projectsWindow, args.settings, autosave.Get(), args.selfTestType, scratchProject,
            scratchProject && !tryoutScripts.projectDirectory.IsEmpty(), shaper.Value(), kinds,
            assetEditing.IsStarted() ? &assetEditors : nullptr, drawers, toolBar, statusToolBar,
            exits, assetEditing.IsStarted() ? &saveContent : nullptr, sparksDictionary, tryout,
            assetSource, *args.modules, scenes,
            {.menus = &menus,
             .bake = &lightBake,
             .preferences = &lightingPreferences,
             .results = &lightingResults,
             .unbuilt = &unbuiltLighting},
            {.menus = &menus, .build = &navigationBuild, .preferences = &navigationPreferences},
            {.majorTabs = majorTabs, .levelBar = menuBar, .homeBar = homeMenuBar}, assetBrowsing,
            *selfTestPlan);
    }

    if (args.snapshot) {
        return WriteShellSnapshot(allocator, windows, *primary.Value());
    }

    // 시작 레벨이다(38장 STD204 세부 1 — 알림을 붙인 뒤, 창을 보이기 전). 엔진 전용과 게임 모듈을
    // 붙이지 못한 실행은 열지 않는다. 자동 저장 복구가 기다리면 복구 창이 닫힌 뒤 연다.
    if (projectDirectory.IsEmpty() || args.projectRebuild.failed) {
        if (!args.startupLevel.IsEmpty()) {
            Log::Warning(LogEditorFramework, "The startup level option is ignored ({Reason})",
                         projectDirectory.IsEmpty()
                             ? StringView("no project is open")
                             : StringView("the game modules are not loaded"));
        }
    } else {
        startupLevel.Begin(args.startupLevel, autosave && autosave->HasPendingRestore());
    }

    if (auto shown = ShowFirstFrame(args, windows, *primary.Value()); !shown) {
        return ExitCode(ShellExit::LoopFailed);
    }

    // 첫 화면까지 왔다 — 자동 로드 실패 표지를 지운다(43장 STD263).
    startup.FinishStartup();
    // 연 프로젝트를 다음 시작 프로젝트로 남기고 최근 목록 맨 앞에 넣는다(30.4절 8 ST7c2 — 창을 보인
    // 뒤). 게임 모듈을 붙이지 못한 실행은 넣지 않는다(다시 빌드 뒤 다시 띄운 실행이 넣는다).
    if (!args.projectRebuild.failed) {
        startup.StoreCurrentProject();
    }

    if (recentLoaded && !currentDescriptor.IsEmpty() && !args.projectRebuild.failed) {
        recent.Remember(currentDescriptor.View());
        // 열린 Open Project 창은 새 목록으로 다시 묶는다.
        projectsWindow.Refresh();
    }

    if (auto ran = windows.Run(); !ran) {
        Log::Error(LogEditorFramework, "The shell loop stopped ({Error})",
                   ErrorCodeName(ran.Error()));
        return ExitCode(ShellExit::LoopFailed);
    }

    // 정상 끝이다(32장 32.3 — 테이블을 restoreEnabled: false로, 비정상 끝은 복구 켜짐으로 남긴다).
    if (autosave) {
        autosave->Shutdown();
    }

    // Run 끝에 떠 있는 창이 닫혔다 — 그 창의 탭은 닫힌 채 등록만 주 독 영역으로 돌아왔다(UiToolkit
    // 33.19절). 떠 있던 창의 자리와 배치는 독 창 제어가 기록해 두었고 함께 저장된다(20.12절 8).
    // 저장 실패 원인은 LayoutFile이 남긴다. 읽지 못한 파일로 막힌 저장은 건너뛴다(덮어쓰지 않는
    // 것이 의도다 — 원인은 복원 때 Error로 남았다).
    extensions.CloseTransientPanels();
    if (layout.CanSave()) {
        if (auto saved = layout.Save(); !saved) {
            return ExitCode(ShellExit::LayoutSaveFailed);
        }
    }

    // 다시 빌드 창의 Quit이다(13 — 30.4절 7 ST7d3).
    if (rebuildWindow && rebuildWindow->ExitCode() != 0) {
        return rebuildWindow->ExitCode();
    }

    return ExitCode(ShellExit::Success);
}

// 시작 화면에 셸의 시작 단계를 알린다(16.14절 — 시작 화면 없는 실행은 아무것도 하지 않는다).
void EnterStartupStage(const EditorShellArgs& args, ShellStartupStage stage) noexcept {
    if (args.splash != nullptr && args.enterStartupStage != nullptr) {
        args.enterStartupStage(args.splash, stage);
    }
}

} // namespace

int32 EditorFrameworkModule::RunShell(const EditorShellArgs& args) noexcept {
    if (args.allocator == nullptr || args.modules == nullptr) {
        Log::Error(LogEditorFramework,
                   "The shell was started without an allocator or module loader");
        return ExitCode(ShellExit::InvalidArguments);
    }

    // 시작 화면 칸은 셋이 함께 있거나 함께 없다(호스트 계약 — 일부만 오면 시작 화면이 닫히지
    // 않는다).
    const bool splashParts[] = {args.splash != nullptr, args.canHideSplash != nullptr,
                                args.hideSplash != nullptr};
    if (splashParts[0] != splashParts[1] || splashParts[1] != splashParts[2]) {
        Log::Error(LogEditorFramework,
                   "The shell was started with an incomplete splash handoff (splash, canHide and "
                   "hide must be given together)");
        return ExitCode(ShellExit::InvalidArguments);
    }

    // 로그 칸은 함께 있거나 함께 없다(21.3절 1).
    if ((args.logs != nullptr) != static_cast<bool>(args.logSink)) {
        Log::Error(LogEditorFramework,
                   "The shell was started with an incomplete log handoff (logs and logSink must be "
                   "given together)");
        return ExitCode(ShellExit::InvalidArguments);
    }

    if (args.selfTest && args.snapshot) {
        Log::Error(LogEditorFramework, "--self-test and --snapshot cannot be combined");
        return ExitCode(ShellExit::InvalidArguments);
    }

    if (args.homeTest && !args.selfTest) {
        Log::Error(LogEditorFramework, "--home-test needs --self-test");
        return ExitCode(ShellExit::InvalidArguments);
    }

    if (!args.selfTestScripts.IsEmpty() &&
        (!args.selfTest || args.homeTest || !args.projectDirectory.IsEmpty())) {
        Log::Error(LogEditorFramework,
                   "--self-test-scripts needs --self-test without a project or --home-test");
        return ExitCode(ShellExit::InvalidArguments);
    }

    const bool choosesChecks = !args.selfTestOnly.IsEmpty() || !args.selfTestSkip.IsEmpty() ||
                               !args.selfTestPart.IsEmpty() || args.selfTestList;
    if ((choosesChecks || !args.selfTestFolder.IsEmpty()) && !args.selfTest) {
        Log::Error(LogEditorFramework,
                   "--self-test-only, --self-test-skip, --self-test-part, --self-test-list and "
                   "--self-test-folder need --self-test");
        return ExitCode(ShellExit::InvalidArguments);
    }

    if (choosesChecks && args.homeTest) {
        Log::Error(LogEditorFramework, "--home-test runs all of its checks; it cannot choose them");
        return ExitCode(ShellExit::InvalidArguments);
    }

    const bool takesCaptures = !args.captureRequests.IsEmpty();
    if (takesCaptures && (args.selfTest || args.snapshot)) {
        Log::Error(LogEditorFramework,
                   "--capture-requests cannot be combined with --self-test or --snapshot");
        return ExitCode(ShellExit::InvalidArguments);
    }

    if (auto folder =
            SetShellOutputFolder(takesCaptures ? args.captureRequests : args.selfTestFolder);
        !folder) {
        Log::Error(LogEditorFramework,
                   "The --self-test-folder or --capture-requests path is too long ({Error})",
                   ErrorCodeName(folder.Error()));
        return ExitCode(ShellExit::InvalidArguments);
    }

    // 게임 미리보기 언어는 설정에서 읽는다(Localization 8.4절 LZ3f3 — 호스트 계약).
    if (args.previewTextService != nullptr && args.settings == nullptr) {
        Log::Error(LogEditorFramework,
                   "The shell was given a game preview text service without settings");
        return ExitCode(ShellExit::InvalidArguments);
    }

    // 이름을 잘못 쓴 것을 장치를 만들기 전에 안다(16.15절). 실패 원인은 Make가 남긴다.
    Optional<ShellSelfTestPlan> selfTestPlan;
    if (args.selfTest && !args.homeTest) {
        auto plan = ShellSelfTestPlan::Make(
            *args.allocator, ShellSelfTestChecks(),
            {.only = args.selfTestOnly, .skip = args.selfTestSkip, .part = args.selfTestPart},
            args.projectDirectory.IsEmpty());
        if (!plan) {
            return ExitCode(ShellExit::InvalidArguments);
        }

        selfTestPlan.Emplace(Move(plan.Value()));
        if (choosesChecks) {
            selfTestPlan.Value().LogChosen();
        }

        if (args.selfTestList) {
            return ExitCode(ShellExit::Success);
        }

        if (!args.selfTestType.IsEmpty() && !selfTestPlan.Value().IsChosen("Panels")) {
            Log::Error(LogEditorFramework,
                       "--self-test-type is only used by the Panels check, which was not chosen");
            return ExitCode(ShellExit::InvalidArguments);
        }
    }

    // 같은 폴더를 쓰는 두 self-test는 서로의 프로젝트를 지운다.
    platform::FileLock selfTestLock;
    if (args.selfTest) {
        StringBuilder<> lockPath(*args.allocator);
        const StringView folder = ShellOutputFolder();
        lockPath.Append(folder).Append("/SelfTest.lock");
        platform::FileStatus locked = platform::MakeDirectoryTree(
            platform::PhysicalFileSystem(), folder.Data(), folder.ByteCount());
        if (locked) {
            locked = selfTestLock.Acquire(lockPath.View().Data(), lockPath.ByteCount(), 0);
        }

        if (!locked) {
            Log::Error(LogEditorFramework,
                       "Another self-test may be using '{Folder}' ({Error}); give this one its own "
                       "--self-test-folder",
                       folder, ErrorCodeName(FileErrorCode(locked)));
            return ExitCode(ShellExit::InvalidArguments);
        }
    }

    // 창을 띄우는 실행은 모니터별 DPI를 인식한다(UI 툴킷 19.2절). self-test·snapshot은 배율 1이다.
    const bool headless = args.selfTest || args.snapshot;
    if (!headless) {
        (void)platform::EnableHighDpiAwareness();
    }

    Allocator& allocator = *args.allocator;
    // 장치 생성과 lane 시작 작업(셰이더 컴파일)이 시작 화면 Shaders 단계다(16.14절).
    EnterStartupStage(args, ShellStartupStage::Shaders);
    // 장치는 렌더 lane이 소유하고 UI는 LaneUiRenderer로만 그린다(UI 툴킷 18.5절). self-test는
    // 소프트웨어 장치다. self-test는 늘 검증 계층을 켜고 그 오류를 실패로 본다(16.6절). 사람이 보는
    // 실행은 인자로만 켠다(느리다 — UE -d3ddebug·-gpuvalidation).
    auto created = CreateShellDevice(allocator, *args.modules, args.graphicsBackend,
                                     {.enableValidation = args.selfTest || args.graphicsValidation,
                                      .enableGpuValidation = args.gpuValidation,
                                      .preferSoftware = headless || args.softwareDevice});
    if (!created) {
        return ExitCode(ShellExit::DeviceFailed);
    }

    // 검증 계층이 설치되지 않은 기계는 장치가 검증 없이 계속한다. 그러면 오류 수가 늘 0이므로
    // 검증하지 않았음을 눈에 띄게 남긴다(16.6절).
    const graphics::DeviceInfo& deviceInfo = created.Value()->Info();
    if ((args.selfTest || args.graphicsValidation) && !deviceInfo.validationEnabled) {
        Log::Warning(LogEditorFramework,
                     "Graphics validation was requested but the {Backend} validation layer is not "
                     "available; graphics errors are not checked in this run",
                     StringView(graphics::BackendName(args.graphicsBackend)));
    }

    if (args.softwareDevice && !deviceInfo.software) {
        Log::Warning(LogEditorFramework,
                     "--warp was given but the {Backend} device does not support it; the graphics "
                     "card is used",
                     StringView(graphics::BackendName(args.graphicsBackend)));
    }

    if (args.gpuValidation && !deviceInfo.gpuValidationEnabled) {
        Log::Warning(LogEditorFramework,
                     "GPU-based validation was requested but the {Backend} device runs without it",
                     StringView(graphics::BackendName(args.graphicsBackend)));
    }

    // 렌더 lane과 그 자원이 모두 닫힌 뒤(종료 정리까지) 검증 오류를 센다.
    const int32 exitCode = RunOnDevice(args, *created.Value(),
                                       selfTestPlan.HasValue() ? &selfTestPlan.Value() : nullptr);
    const uint64 validationErrors = created.Value()->ValidationErrorCount();
    if (validationErrors == 0) {
        return exitCode;
    }

    Log::Error(LogEditorFramework,
               "Graphics validation counted {Count} error(s). The log above has the first debug "
               "layer message of each kind; the last error the device recorded is: {LastError}",
               validationErrors, created.Value()->LastError());
    return args.selfTest && exitCode == ExitCode(ShellExit::Success)
               ? ExitCode(ShellExit::SelfTestFailed)
               : exitCode;
}

int32 EditorFrameworkModule::RunOnDevice(const EditorShellArgs& args, graphics::Device& device,
                                         ShellSelfTestPlan* selfTestPlan) noexcept {
    const bool headless = args.selfTest || args.snapshot;
    Allocator& allocator = *args.allocator;

    // 렌더러 자원을 쓰는 객체(RunWindows 안)가 모두 부서진 뒤, 장치보다 먼저 닫힌다.
    ShellRenderLane renderLane(allocator, device);
    const Result<void> started = renderLane.Start(*args.modules);
    EnterStartupStage(args, ShellStartupStage::FirstFrame);
    if (!started) {
        return ExitCode(ShellExit::LaneFailed);
    }

    EditorLaneProcessor& processor = renderLane.Processor();
    ui::LaneUiRenderer& renderer = renderLane.Ui();
    // 셸 장면 렌더 서비스다(37장 STD201): 패널·레벨·Tryout(RunWindows 안)보다 먼저 만들어 나중에,
    // lane Shutdown 전에 부순다. 기능 모듈은 확장 등록부에서 찾는다.
    ShellSceneRendering scenes(allocator, renderLane.Lane(), device, processor.Scenes(), renderer);
    extensions_.AttachScenes(&scenes);
    ROCKS_ON_SCOPE_EXIT {
        extensions_.AttachScenes(nullptr);
    };
    if (args.settings != nullptr) {
        if (auto followed = scenes.Views().FollowSettings(*args.settings); !followed) {
            Log::Warning(LogEditorFramework,
                         "Viewports that are not real time will not redraw when a setting changes "
                         "({Error})",
                         ErrorCodeName(followed.Error()));
        }
    }

    // 텍스처 편집기의 그리기 서비스다(TextureEditor 7.2절).
    ShellTexturePreview textures(allocator, scenes, processor.TexturePreview());
    // 글꼴 구성은 도구 글꼴 묶음, backend 생성(ClientOnly)은 여기다(16.4절).
    if (!fonts_) {
        auto made = UniquePtr<ui::ToolFontSet>::TryMake(allocator, allocator);
        if (!made) {
            Log::Error(LogEditorFramework, "The shell font set could not be allocated ({Error})",
                       ErrorCodeName(made.Error()));
            return ExitCode(ShellExit::FontsFailed);
        }

        fonts_ = Move(made.Value());
        // 실패 원인은 ToolFontSet이 Error로 남긴다.
        if (!fonts_->Load()) {
            return ExitCode(ShellExit::FontsFailed);
        }

        if (auto ready = text::InitializeTextLibraries(fonts_->IcuData()); !ready) {
            Log::Error(LogEditorFramework, "The text libraries could not be initialized ({Error})",
                       ErrorCodeName(ready.Error()));
            return ExitCode(ShellExit::FontsFailed);
        }
    }

    ui::FontText font(allocator, renderer);
    auto backend = text::CreateTextBackend({.allocator = &allocator});
    if (!backend) {
        Log::Error(LogEditorFramework, "The text backend could not be created ({Error})",
                   ErrorCodeName(backend.Error()));
        return ExitCode(ShellExit::FontsFailed);
    }

    // 에디터는 화면에 글자가 많아 더 큰 atlas를 쓴다(UE SlateRenderingManager와 같은 크기).
    const text::GlyphCacheSettings glyphs{.alphaAtlasSize = text::EditorAlphaAtlasSize,
                                          .distanceFieldAtlasSize =
                                              text::EditorDistanceFieldAtlasSize};
    auto initialized = font.Initialize(Move(backend.Value()), fonts_->Spec(), glyphs);
    if (initialized) {
        // 도구 글꼴 파일의 오류를 시작할 때 안다.
        initialized = font.OpenAllFaces();
    }

    if (!initialized) {
        Log::Error(LogEditorFramework, "The shell font could not be initialized ({Error})",
                   ErrorCodeName(initialized.Error()));
        return ExitCode(ShellExit::FontsFailed);
    }

    // 프로젝트 없는 사람 실행과 홈 self-test는 홈 창이다(43장 STD259·43.4.1절 1 — 주 창 재료를
    // 만들지 않는다).
    if ((!headless && args.projectDirectory.IsEmpty()) || (args.selfTest && args.homeTest)) {
        return RunHome(args, renderer, font, notifications_);
    }

    return RunWindows(args, renderer, font, scenes, textures, extensions_, kinds_, menus_,
                      commands_, shellCommands_, notifications_, worldServices_, selfTestPlan);
}

EditorFrameworkModule::EditorFrameworkModule() noexcept
    : extensions_(allocator_), kinds_(allocator_), menus_(allocator_), commands_(allocator_),
      shellCommands_(allocator_), worldServices_(allocator_) {
}

Result<void> EditorFrameworkModule::RegisterSettings(config::ConfigContext& context) noexcept {
    if (auto registered = context.RegisterSettings<LoadingSavingSettings>(); !registered) {
        return registered;
    }

    if (auto registered = context.RegisterSettings<EditorStartupSettings>(); !registered) {
        return registered;
    }

    // 창 오른쪽 옆 칸의 상태(RocksStrata 20.13절 7)다.
    if (auto registered = context.RegisterSettings<SideDrawerSettings>(); !registered) {
        return registered;
    }

    // Output Log 창의 시각 표시와 거르기(RocksStrata 21.8절)다.
    if (auto registered = context.RegisterSettings<OutputLogSettings>(); !registered) {
        return registered;
    }

    // 소스 열기 편집기(ScriptRuntime 32.122절 d1-D1)다.
    if (auto registered = context.RegisterSettings<SourceCodeAccessSettings>(); !registered) {
        return registered;
    }

    // 조명 굽기의 품질·알림(Docs/Design/Ignis 14.16.7절)이다.
    if (auto registered = context.RegisterSettings<LightingBuildUserSettings>(); !registered) {
        return registered;
    }

    // navmesh 자동 갱신과 알림(Docs/Design/Navigation 15.7절)이다.
    if (auto registered = context.RegisterSettings<NavigationBuildUserSettings>(); !registered) {
        return registered;
    }

    // Tryout(콘솔 이름 tryout.*)이다.
    if (auto region = context.RegisterConsoleRegion(TryoutSettingRegion);
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    if (auto registered = context.RegisterSettings<TryoutPlaySettings>(); !registered) {
        return registered;
    }

    // 지역·언어(에디터 UI 언어·게임 미리보기 언어 — Localization 8.4절 LZ3f3·LZ5e2·LZ5e5a2)다.
    return RegisterPreviewCultureSetting(context);
}

Result<void> EditorFrameworkModule::CollectCommandlets(Array<StringView>& out) const noexcept {
    for (usize index = 0; index < extensions_.CommandletCount(); ++index) {
        if (auto added = out.TryPushBack(extensions_.CommandletNameAt(index)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<int32> EditorFrameworkModule::RunCommandlet(const ShellCommandletArgs& args,
                                                   CommandletOutput& output) noexcept {
    return RunShellCommandlet(args, output, extensions_, notifications_, worldServices_);
}

Result<void> EditorFrameworkModule::Startup(ModuleStartContext&) noexcept {
    if (auto registered = shellCommands_.Register(commands_); !registered) {
        Log::Error(LogEditorFramework, "The shell command sets could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
        return registered;
    }

    return Result<void>::Success();
}

void EditorFrameworkModule::Shutdown() noexcept {
    shellCommands_.Reset();
}

} // namespace rocks::editor

// EditorFramework 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::editor::EditorFrameworkModule, EditorFramework)
