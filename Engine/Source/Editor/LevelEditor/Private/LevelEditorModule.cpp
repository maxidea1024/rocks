#include "LevelEditorLog.h"
#include "LevelScript/LevelScriptMenu.h"
#include "LevelScript/LevelScriptOpener.h"
#include "LevelScript/LevelScriptReferences.h"
#include "Modes/EditorModesTab.h"
#include "Modes/LevelEditorModes.h"
#include "Modes/LevelModeCommands.h"
#include "Navigation/NavigationBuildCommand.h"
#include "Outliner/OutlinerMenus.h"
#include "Outliner/OutlinerView.h"
#include "Placement/PlacementMenus.h"
#include "Selection/LevelEditorCommands.h"
#include "Selection/LevelEditMenu.h"
#include "Selection/LevelSelectMenu.h"
#include "Viewport/LevelThumbnail.h"
#include "Viewport/LevelViewportMenus.h"
#include "Viewport/LevelViewportPanel.h"
#include "Viewport/LevelViewportPreferences.h"
#include "Viewport/LevelViewportToolbar.h"
#include "Viewport/LevelViewportTracker.h"
#include "WorldOverride/WorldOverrideMenu.h"

#include <Base/Compiler.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/MakePrefabUserSettings.generated.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/CommandletExtension.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellPanelIds.h>
#include <EditorFramework/Worlds/EditorWorldView.h>
#include <EditorShellApi/EditorShell.h>
#include <EditorViewport/EditorViewportViewFill.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <LevelEditor/LevelEditorIds.h>
#include <LevelEditor/LevelEditorModuleApi.h>
#include <LevelEditor/LevelViewportUserSettings.generated.h>
#include <LevelEditor/OutlinerUserSettings.generated.h>
#include <LevelEditor/PlacementUserSettings.generated.h>
#include <Localization/Loc.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <Object/NativeClass.h>
#include <SettingsEditor/SettingsEditorModuleApi.h>
#include <UiFramework/Application/Commands.h>

// LevelEditor 모듈의 수명 객체다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md STD63): Startup이
// 셸 확장 등록부에 레벨 viewport 패널(독 영역 가운데 — 37.12절 5)과 Outliner 패널을 등록하고(주
// 영역 오른쪽 — UE 기본 오른쪽 위) 메뉴 등록부에
// Outliner 문맥 메뉴를 올리며(25장 STD82) Shutdown이 토큰을 놓는다. 레벨 열기는 셸(ShellLevels)
// 몫이다(STD62).
namespace rocks::editor {

namespace {

// 패널 표시 이름이다(지역화 문구 — 이 모듈 namespace).
constexpr TextLiteral OutlinerName = Loc("LevelEditor.Panel.Outliner", "Outliner");
// 기본 배치는 독 영역 오른쪽 가장자리의 기둥이다(Docs/Design/RocksStrata 20.9절 STD157 — UE
// LevelEditor_Layout_v1.8의 오른쪽 기둥, 몫 1 : 0.25).
constexpr float OutlinerShare = 0.2f;

Result<SharedPtr<ui::Element>>
MakeOutlinerPanel(const PanelContext& context, ShellExtensions* extensions,
                  LevelViewportTracker* viewports, EditorModeManager* modes,
                  LevelScriptOpener* levelScripts, LevelScriptReferences* references) noexcept {
    if (context.levels == nullptr || !context.shaper) {
        Log::Error(LogLevelEditor,
                   "The Outliner panel needs the shell level session and text shaper");
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    }

    // Tryout이 돌면 게임 World를 보인다(54장 STD371).
    EditorWorldSource& worlds = context.worldView != nullptr
                                    ? static_cast<EditorWorldSource&>(*context.worldView)
                                    : static_cast<EditorWorldSource&>(*context.levels);
    auto panel =
        SharedPtr<OutlinerView>::TryMake(context.allocator, context.allocator, *context.levels,
                                         worlds, context.shaper, context.assets);
    if (!panel) {
        return Result<SharedPtr<ui::Element>>::Failure(panel.Error());
    }

    panel.Value()->SetWorldView(context.worldView);
    panel.Value()->SetMenus(context.menus);
    panel.Value()->SetCommands(context.commands);
    panel.Value()->SetNotifications(context.notifications);
    // World 줄이 World Settings 패널을 연다(41장 41.4절 4).
    panel.Value()->SetExtensions(extensions);
    // Actor 줄 더블클릭이 레벨 viewport들을 그 Actor에 맞춘다(37.15절 3).
    panel.Value()->SetViewports(viewports);
    // 편집 명령(Delete 등)은 활성 편집 모드가 먼저 답한다(51장 STD336).
    panel.Value()->SetModes(modes);
    panel.Value()->SetLevelScripts(levelScripts, references);
    // 셸 안(Outliner는 레벨 세션이 있어야 선다)인데 창 명령 목록이 없으면 빈 화면 단추가 빠진다.
    if (!context.mainFrameCommands) {
        Log::Warning(LogLevelEditor,
                     "The Outliner has no main frame commands; the empty view shows no buttons");
    }

    panel.Value()->SetMainFrameCommands(context.mainFrameCommands);
    // 배치 묶음(Place Actor)·Asset Options가 찾는 레벨 편집 메뉴 문맥이다(36장 36.3절 17·20).
    panel.Value()->SetMenuContext({.levels = context.levels,
                                   .types = context.types,
                                   .settings = context.settings,
                                   .tryout = context.tryout,
                                   .assets = context.assets,
                                   .browsing = context.assetBrowsing,
                                   .kinds = context.kinds,
                                   .sparks = context.sparks,
                                   .sourceCode = context.sourceCode,
                                   .notifications = context.notifications,
                                   .window = panel.Value().Get(),
                                   .shaper = context.shaper});
    if (auto ready = panel.Value()->Initialize(); !ready) {
        Log::Error(LogLevelEditor, "The Outliner panel could not be built ({Error})",
                   ErrorCodeName(ready.Error()));
        return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(panel.Value());
}

// 레벨 viewport 패널 표시 이름이다(UE 탭 이름 — 37.12절 5).
constexpr TextLiteral LevelViewportName = Loc("LevelEditor.Panel.Viewport", "Viewport 1");

// 레벨 viewport 패널 내용 재료다(모듈 객체 — 패널보다 오래 산다).
struct LevelViewportServices {
    LevelViewportTracker* tracker = nullptr;
    LevelViewportPreferences* preferences = nullptr;
    EditorModeManager* modes = nullptr;
    const LevelModeCommands* modeCommands = nullptr;
    PlacementMenus* placement = nullptr;
};

Result<SharedPtr<ui::Element>>
MakeLevelViewportPanel(const PanelContext& context,
                       const LevelViewportServices& services) noexcept {
    if (context.levels == nullptr || !context.shaper) {
        Log::Error(LogLevelEditor,
                   "The level viewport panel needs the shell level session and text shaper");
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    }

    const LevelViewportPanelArgs args{
        .scenes = context.scenes,
        .commands = context.commands,
        .menus = context.menus,
        .tryout = context.tryout,
        .tryoutViewports = context.tryoutViewports,
        .lighting = context.lighting,
        .lightingViews = context.lightingViews,
        .navigation = context.navigation,
        .tracker = services.tracker,
        .preferences = services.preferences,
        .keys = context.levelKeys,
        .settings = context.settings,
        .assets = context.assets,
        .modes = services.modes,
        .modeCommands = services.modeCommands,
        .kinds = context.kinds,
        .placement = services.placement,
        .tryoutWorld = context.worldView != nullptr ? &context.worldView->TryoutSource() : nullptr,
        .notifications = context.notifications,
        .browsing = context.assetBrowsing};
    auto panel = SharedPtr<LevelViewportPanel>::TryMake(context.allocator, context.allocator,
                                                        *context.levels, context.shaper, args);
    if (!panel) {
        return Result<SharedPtr<ui::Element>>::Failure(panel.Error());
    }

    if (auto ready = panel.Value()->Initialize(); !ready) {
        Log::Error(LogLevelEditor, "The level viewport panel could not be built ({Error})",
                   ErrorCodeName(ready.Error()));
        return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(panel.Value());
}

bool CheckLevelViewportPanel(ui::Element& content, const PanelSelfCheckContext& context) noexcept {
    if (&content.GetType() != &LevelViewportPanel::StaticType()) {
        Log::Error(LogLevelEditor, "Shell self-test check failed: the level viewport content is a "
                                   "LevelViewportPanel");
        return false;
    }

    return ui::StaticElementCast<LevelViewportPanel>(content).SelfCheck(context);
}

bool CheckOutlinerPanel(ui::Element& content, const PanelSelfCheckContext& context) noexcept {
    if (&content.GetType() != &OutlinerView::StaticType()) {
        Log::Error(LogLevelEditor,
                   "Shell self-test check failed: the Outliner content is an OutlinerView");
        return false;
    }

    return ui::StaticElementCast<OutlinerView>(content).SelfCheck(context);
}

class LevelEditorModule final : public LevelEditorModuleApi {
public:
    // 배치 사용자 설정(Editor branch Placement 절 — 36.3절 15)을 등록한다(HostSettings가 모듈 표
    // 순서로 부른다).
    // 레벨 viewport 사용자 설정(Editor branch LevelViewport 절 — 37.12절 7)과 Outliner 보기
    // 설정(Outliner 절 — 46.6절)도 등록한다.
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        Result<void> registered = context.RegisterSettings<PlacementUserSettings>();
        if (registered) {
            registered = context.RegisterSettings<LevelViewportUserSettings>();
        }

        if (registered) {
            registered = context.RegisterSettings<OutlinerUserSettings>();
        }

        // 고른 Actor로 prefab을 만드는 창의 값이다(Docs/Design/Prefab 16.45.21절).
        if (registered) {
            registered = context.RegisterSettings<MakePrefabUserSettings>();
        }

        return registered;
    }

    EditorModeManager& Modes() noexcept override {
        return modes_.Manager();
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* shell = context.Loader().Find<EditorShell>(EditorShell::ModuleName);
        if (shell == nullptr) {
            Log::Error(LogLevelEditor, "The level editor needs the shell module {Module}",
                       StringView(EditorShell::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        // Sparks 메뉴 Project Settings 절의 프로젝트 값 쓰기 길이다(41장 41.6절 3 — 의존 모듈이라
        // 먼저 올라 있다).
        auto* settings =
            context.Loader().Find<SettingsEditorModuleApi>(SettingsEditorModuleApi::ModuleName);
        if (settings == nullptr) {
            Log::Error(LogLevelEditor, "The level editor needs the settings editor module {Module}",
                       StringView(SettingsEditorModuleApi::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        // 편집 모드를 셸에 잇는다(51장 STD330 — 실패는 LevelEditorModes가 알린다). 패널이 그
        // 관리자를 듣는다.
        if (auto started = modes_.Start(shell->Extensions(), shell->Notifications()); !started) {
            return started;
        }

        auto registered = RegisterParts(*shell, *settings, context);
        if (registered) {
            registered = RegisterCommandlets(*shell, context);
            if (registered) {
                registered = StartModeParts(*shell, context);
            }

            if (!registered) {
                ReleaseParts();
            }
        }

        if (!registered) {
            modes_.Stop();
        }

        return registered;
    }

    void Shutdown() noexcept override {
        modesTab_.Stop();
        ReleaseParts();
        modes_.Stop();
    }

private:
    // 모드 명령, 콤보, Modes 패널을 올린다(51.6·51.7절). viewport 패널 확장이 먼저 있어야 한다(그
    // 왼쪽에 붙는다). 실패하면 올린 것을 모두 놓는다.
    Result<void> StartModeParts(EditorShell& shell, ModuleStartContext& context) noexcept {
        auto started = modeCommands_.Start({.modes = &modes_.Manager(),
                                            .commands = &shell.Commands(),
                                            .extensions = &shell.Extensions(),
                                            .menus = &shell.Menus(),
                                            .lease = context.Lease()});
        if (!started) {
            Log::Error(LogLevelEditor, "The editor mode commands could not be registered ({Error})",
                       ErrorCodeName(started.Error()));
            return started;
        }

        started = modesTab_.Start({.modes = &modes_.Manager(),
                                   .extensions = &shell.Extensions(),
                                   .tracker = &viewportTracker_,
                                   .lease = context.Lease()});
        if (!started) {
            Log::Error(LogLevelEditor, "The Modes panel could not be registered ({Error})",
                       ErrorCodeName(started.Error()));
        }

        return started;
    }

    // 창 없이 도는 명령을 올린다(Docs/Design/RocksStrata 55장).
    Result<void> RegisterCommandlets(EditorShell& shell, ModuleStartContext& context) noexcept {
#if ROCKS_WITH_EDITOR_DATA
        auto build = shell.Extensions().RegisterCommandlet(
            {.name = NavigationBuildCommandName,
             .run = CommandletExtension::Run::CreateStatic(&RunNavigationBuildCommand),
             .needsScene = true,
             .lease = context.Lease()});
        if (!build) {
            Log::Error(LogLevelEditor, "The command {Command} could not be registered ({Error})",
                       NavigationBuildCommandName, ErrorCodeName(build.Error()));
            return Result<void>::Failure(build.Error());
        }

        buildNavigationToken_ = Move(build.Value());
#else
        (void)shell;
        (void)context;
#endif
        return Result<void>::Success();
    }

    // RegisterParts와 모드 명령을 놓는다. 패널을 먼저 닫아 패널이 쓰는 명령·메뉴·tool bar 확장이
    // 그 뒤에 빠진다.
    void ReleaseParts() noexcept {
        buildNavigationToken_.Reset();
        activeViewportToken_.Reset();
        thumbnailToken_.Reset();
        viewportToken_.Reset();
        token_.Reset();
        modeCommands_.Stop();
        menus_.Reset();
        editMenu_.Stop();
        levelScriptsToken_.Reset();
        levelScriptReferencesToken_.Reset();
        placement_.SetViewports(nullptr);
        commandsToken_.Reset();
    }

    // 명령, 패널, 메뉴를 셸에 올린다. 실패하면 올린 것을 모두 놓는다.
    Result<void> RegisterParts(EditorShell& shell, SettingsEditorModuleApi& settings,
                               ModuleStartContext& context) noexcept {
        // 명령 셋을 먼저 올린다(Outliner가 열 때 범위 목록을 만든다 — 36장 36.3절 18).
        if (auto commands = RegisterCommands(shell, context); !commands) {
            return commands;
        }

        // 레벨 viewport를 Outliner보다 먼저 등록한다(37.12절 5 — 기준 없는 확장은 등록 순으로
        // 열린다: 처음 열리는 viewport가 독 영역 가운데를 채우고 Outliner가 오른쪽 가장자리에
        // 붙는다).
        const LevelViewportServices* services = &viewportServices_;
        auto viewport = shell.Extensions().RegisterPanel(
            {.panel = {.id = ShellViewportPanelId,
                       .displayName = LevelViewportName,
                       .owner = LevelEditorModuleName,
                       .makeContent = PanelContentFactory::CreateLambda(
                           [services](const PanelContext& panelContext) noexcept {
                               return MakeLevelViewportPanel(panelContext, *services);
                           }),
                       .icon = panel_icons::Viewport},
             .lease = context.Lease(),
             .selfCheck = PanelSelfCheck::CreateStatic(&CheckLevelViewportPanel)});
        if (!viewport) {
            Log::Error(LogLevelEditor, "The level viewport panel could not be registered ({Error})",
                       ErrorCodeName(viewport.Error()));
            commandsToken_.Reset();
            return Result<void>::Failure(viewport.Error());
        }

        ShellExtensions* extensions = &shell.Extensions();
        LevelViewportTracker* viewports = &viewportTracker_;
        EditorModeManager* modes = &modes_.Manager();
        LevelScriptOpener* levelScripts = &levelScripts_;
        LevelScriptReferences* references = &levelScriptReferences_;
        auto token = shell.Extensions().RegisterPanel(
            {.panel = {.id = OutlinerPanelId,
                       .displayName = OutlinerName,
                       .owner = LevelEditorModuleName,
                       .makeContent = PanelContentFactory::CreateLambda(
                           [extensions, viewports, modes, levelScripts,
                            references](const PanelContext& panelContext) noexcept {
                               return MakeOutlinerPanel(panelContext, extensions, viewports, modes,
                                                        levelScripts, references);
                           }),
                       .icon = panel_icons::Outliner},
             .placement = {.side = ui::DockSide::Right, .share = OutlinerShare, .edge = true},
             .lease = context.Lease(),
             .selfCheck = PanelSelfCheck::CreateStatic(&CheckOutlinerPanel)});
        if (!token) {
            Log::Error(LogLevelEditor, "The Outliner panel could not be registered ({Error})",
                       ErrorCodeName(token.Error()));
            viewport.Value().Reset();
            commandsToken_.Reset();
            return Result<void>::Failure(token.Error());
        }

        auto menus = RegisterOutlinerMenus(shell.Menus(), context.Lease());
        if (!menus) {
            Log::Error(LogLevelEditor,
                       "The Outliner context menu could not be registered ({Error})",
                       ErrorCodeName(menus.Error()));
            token.Value().Reset();
            viewport.Value().Reset();
            commandsToken_.Reset();
            return Result<void>::Failure(menus.Error());
        }

        // 배치 메뉴(Add 메뉴 Place Actors·Recent, Outliner Place Actor — 36장 36.3절 17)는 같은
        // 소유자로 더한다(모듈이 내려가면 함께 빠진다).
        Result<void> added = RegisterLevelViewportMenus(shell.Menus(), menus.Value());
        if (added) {
            added = placement_.Register(shell.Menus(), menus.Value());
        }

        if (!added) {
            Log::Error(LogLevelEditor, "The placement menus could not be registered ({Error})",
                       ErrorCodeName(added.Error()));
        }

        // 주 메뉴 Select(36.3절 18)도 같은 소유자다.
        if (added) {
            added = selectMenu_.Register(shell.Menus(), menus.Value(), shell.Commands());
            if (!added) {
                Log::Error(LogLevelEditor, "The Select menu could not be registered ({Error})",
                           ErrorCodeName(added.Error()));
            }
        }

        // 주 메뉴 Edit의 Duplicate·Delete(61.5절)도 같은 소유자다.
        if (added) {
            added = editMenu_.Register(shell.Menus(), menus.Value(),
                                       {.commands = &shell.Commands(),
                                        .modes = &modes_.Manager(),
                                        .tracker = &viewportTracker_});
            if (!added) {
                Log::Error(LogLevelEditor, "The level Edit menu could not be registered ({Error})",
                           ErrorCodeName(added.Error()));
            }
        }

        // 주 툴바 Sparks 콤보와 Project Settings·World Override 절(41장 41.6절 1·3)도 같은
        // 소유자다.
        if (added) {
            added = worldOverride_.Register(shell.Menus(), menus.Value(), settings);
            if (!added) {
                Log::Error(LogLevelEditor,
                           "The Sparks tool bar menu could not be registered ({Error})",
                           ErrorCodeName(added.Error()));
            }
        }

        // 그 메뉴의 Level Scripts 묶음과 기다리기의 프레임 확장이다(LevelScript 11.10절).
        if (added) {
            added = levelScriptMenu_.Register(shell.Menus(), menus.Value());
            if (added) {
                added = RegisterLevelScripts(shell.Extensions(), context.Lease());
            }

            if (!added) {
                Log::Error(LogLevelEditor,
                           "The level script commands could not be registered ({Error})",
                           ErrorCodeName(added.Error()));
            }
        }

        // 레벨 viewport 툴바(37.12절 6)도 같은 소유자다.
        if (added) {
            added = viewportToolbar_.Register(shell.Menus(), menus.Value());
            if (!added) {
                Log::Error(LogLevelEditor,
                           "The level viewport tool bar could not be registered ({Error})",
                           ErrorCodeName(added.Error()));
            }
        }

        if (added) {
            added = RegisterThumbnail(shell.Extensions(), context.Lease());
        }

        if (added) {
            added = RegisterActiveViewport(shell.Extensions(), context.Lease());
        }

        if (!added) {
            activeViewportToken_.Reset();
            thumbnailToken_.Reset();
            // 패널(창 목록 등록)을 먼저 놓아 열린 패널이 메뉴 확장보다 먼저 닫히게 한다.
            viewport.Value().Reset();
            token.Value().Reset();
            menus.Value().Reset();
            editMenu_.Stop();
            levelScriptsToken_.Reset();
            levelScriptReferencesToken_.Reset();
            commandsToken_.Reset();
            return added;
        }

        // 배치 메뉴는 지금 viewport 카메라 앞에 놓는다(37.12절 8).
        placement_.SetViewports(&viewportTracker_);
        token_ = Move(token.Value());
        viewportToken_ = Move(viewport.Value());
        menus_ = Move(menus.Value());
        return Result<void>::Success();
    }

    // 레벨 스크립트 열기와 참조 추가가 컴파일을 기다리는 동안 셸 프레임을 받는다. 셸에서 떨어지기
    // 전에 기다리기를 끝낸다.
    Result<void> RegisterLevelScripts(ShellExtensions& extensions,
                                      const ModuleLease& lease) noexcept {
        auto token = extensions.RegisterFrameExtension(
            {.owner = LevelEditorModuleName,
             .update = Delegate<void()>::CreateRaw(&levelScripts_, &LevelScriptOpener::Update),
             .needsFrames =
                 Delegate<bool()>::CreateRaw(&levelScripts_, &LevelScriptOpener::NeedsFrames),
             .detach = Delegate<void()>::CreateRaw(&levelScripts_, &LevelScriptOpener::Detach),
             .lease = lease});
        if (!token) {
            return Result<void>::Failure(token.Error());
        }

        auto references = extensions.RegisterFrameExtension(
            {.owner = LevelEditorModuleName,
             .update = Delegate<void()>::CreateRaw(&levelScriptReferences_,
                                                   &LevelScriptReferences::Update),
             .needsFrames = Delegate<bool()>::CreateRaw(&levelScriptReferences_,
                                                        &LevelScriptReferences::NeedsFrames),
             .detach = Delegate<void()>::CreateRaw(&levelScriptReferences_,
                                                   &LevelScriptReferences::Detach),
             .lease = lease});
        if (!references) {
            return Result<void>::Failure(references.Error());
        }

        levelScriptsToken_ = Move(token.Value());
        levelScriptReferencesToken_ = Move(references.Value());
        return Result<void>::Success();
    }

    // 레벨 썸네일을 등록한다(52.4절 16 — 저장할 때 지금 viewport의 모습을 찍어 둔다).
    Result<void> RegisterThumbnail(ShellExtensions& extensions, const ModuleLease& lease) noexcept {
        const TypeId types[] = {ObjectTypeIdOf<LevelAsset>()};
        auto token = extensions.RegisterAssetThumbnail(
            types, {.make = AssetThumbnailMaker::CreateLambda(
                        [viewports = &viewportTracker_](const AssetThumbnailArgs& args) noexcept {
                            return MakeLevelThumbnail(args, *viewports);
                        }),
                    .isSnapshot = true,
                    .version = LevelThumbnailVersion,
                    .lease = lease});
        if (!token) {
            Log::Error(LogLevelEditor, "The level thumbnails could not be registered ({Error})",
                       ErrorCodeName(token.Error()));
            return Result<void>::Failure(token.Error());
        }

        thumbnailToken_ = Move(token.Value());
        return Result<void>::Success();
    }

    // 지금 viewport의 렌더 타깃을 셸에 알린다(43.4.5절 6 — 끝낼 때 프로젝트 썸네일을 찍는다).
    Result<void> RegisterActiveViewport(ShellExtensions& extensions,
                                        const ModuleLease& lease) noexcept {
        auto token = extensions.RegisterActiveViewport(
            {.owner = LevelEditorModuleName,
             .renderTarget = Delegate<ui::UiTextureId()>::CreateLambda(
                 [viewports = &viewportTracker_]() noexcept {
                     const LevelViewportPanel* const panel = viewports->Current();
                     return panel != nullptr ? panel->Viewport().ShownTarget() : ui::NoUiTexture;
                 }),
             .shownCamera = Delegate<Optional<SceneViewCamera>()>::CreateLambda(
                 [viewports = &viewportTracker_]() noexcept {
                     const LevelViewportPanel* const panel = viewports->Current();
                     return panel != nullptr
                                ? Optional<SceneViewCamera>(panel->Viewport().ShownCamera())
                                : Optional<SceneViewCamera>();
                 }),
             .camera = Delegate<bool(render::ViewDesc&)>::CreateLambda(
                 [viewports = &viewportTracker_](render::ViewDesc& view) noexcept {
                     const LevelViewportPanel* const panel = viewports->Current();
                     return panel != nullptr &&
                            FillEditorViewportCamera(panel->Viewport().Navigation().Camera(),
                                                     panel->Viewport().PixelSize(), view);
                 }),
             .lease = lease});
        if (!token) {
            Log::Error(LogLevelEditor,
                       "The active level viewport could not be registered ({Error})",
                       ErrorCodeName(token.Error()));
            return Result<void>::Failure(token.Error());
        }

        activeViewportToken_ = Move(token.Value());
        return Result<void>::Success();
    }

    // 명령 셋 "LevelEditor"를 정의해 등록한다(부모 Strata.Generic — 충돌 범위). 정의는 한 번
    // 만든다(다시 시작하면 같은 정의를 올린다).
    Result<void> RegisterCommands(EditorShell& shell, ModuleStartContext& context) noexcept {
        Result<void> defined = DefineLevelEditorCommands(commandSet_);
        const ui::CommandSet* generic = shell.Commands().FindSet(GenericCommandSetName);
        if (defined && generic == nullptr) {
            Log::Error(LogLevelEditor, "The level editor commands need the shell command set {Set}",
                       GenericCommandSetName);
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (defined) {
            defined = commandSet_.SetParent(generic);
        }

        if (!defined) {
            Log::Error(LogLevelEditor, "The level editor commands could not be defined ({Error})",
                       ErrorCodeName(defined.Error()));
            return defined;
        }

        auto token =
            shell.Commands().RegisterSet(LevelEditorCommandSetName, commandSet_, context.Lease());
        if (!token) {
            Log::Error(LogLevelEditor,
                       "The level editor commands could not be registered ({Error})",
                       ErrorCodeName(token.Error()));
            return Result<void>::Failure(token.Error());
        }

        commandsToken_ = Move(token.Value());
        return Result<void>::Success();
    }

    SystemAllocator allocator_;
    // 편집 모드다. 패널과 다른 모듈의 등록 토큰보다 오래 산다.
    LevelEditorModes modes_{allocator_};
    LevelModeCommands modeCommands_{allocator_};
    // 명령 셋이다(등록 토큰보다 먼저 선언 — 토큰이 등록을 푼 뒤 부서진다).
    ui::CommandSet commandSet_{allocator_};
    // 배치 메뉴·Select 메뉴·Edit 메뉴·Sparks 콤보다(메뉴 토큰보다 먼저 선언 — 토큰이 묶음을 뺀 뒤
    // 부서진다).
    PlacementMenus placement_{allocator_};
    LevelSelectMenu selectMenu_{allocator_};
    LevelEditMenu editMenu_{allocator_};
    WorldOverrideMenu worldOverride_{allocator_};
    LevelScriptOpener levelScripts_{allocator_};
    LevelScriptReferences levelScriptReferences_{allocator_};
    LevelScriptMenu levelScriptMenu_{allocator_, levelScripts_};
    LevelViewportToolbar viewportToolbar_{allocator_};
    // 레벨 viewport 패널이 쓰는 모듈 객체다(패널 확장 토큰보다 먼저 선언 — 패널이 모두 부서진 뒤
    // 부서진다, 37.12절 5·7).
    LevelViewportTracker viewportTracker_{allocator_};
    LevelViewportPreferences viewportPreferences_{allocator_};
    LevelViewportServices viewportServices_{.tracker = &viewportTracker_,
                                            .preferences = &viewportPreferences_,
                                            .modes = &modes_.Manager(),
                                            .modeCommands = &modeCommands_,
                                            .placement = &placement_};
    EditorModesTab modesTab_;
    ShellExtensionToken viewportToken_;
    ShellExtensionToken token_;
    ShellExtensionToken thumbnailToken_;
    ShellExtensionToken levelScriptsToken_;
    ShellExtensionToken levelScriptReferencesToken_;
    ShellExtensionToken activeViewportToken_;
    ShellExtensionToken buildNavigationToken_;
    MenuOwnerToken menus_;
    CommandSetToken commandsToken_;
};

} // namespace

} // namespace rocks::editor

ROCKS_IMPLEMENT_MODULE(rocks::editor::LevelEditorModule, LevelEditor)
