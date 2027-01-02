#include <Base/Compiler.h>
#include <Core/Module/ModuleEntry.h>

#if ROCKS_WITH_EDITOR_DATA

#include "Commandlets/TerrainGrassCommand.h"
#include "Commandlets/TerrainTransferCommands.h"
#include "Grass/TerrainSceneGrassRenderer.h"
#include "Grass/TerrainShellSceneDriver.h"
#include "Layers/TerrainLayerInfoKind.h"
#include "Menus/TerrainBuildMenu.h"
#include "Mode/TerrainEditCommands.h"
#include "Mode/TerrainEditMode.h"
#include "Mode/TerrainViewMenu.h"
#include "Panel/Patch/TerrainPatchDetails.h"
#include "Panel/Proxy/TerrainProxyDetails.h"
#include "Panel/ScriptBrush/TerrainBrushDetails.h"
#include "Panel/Spline/TerrainSplineDetails.h"
#include "RenderTargets/TerrainTargetCommands.h"
#include "RenderTargets/TerrainTargetShell.h"
#include "TerrainEditorHoleNotice.h"
#include "TerrainEditorLog.h"

#include <Config/ConfigContext.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorBackend/WorldEditing/EditorWorldServiceToken.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <EditorFramework/Commands/CommandSetToken.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Shell/CommandletExtension.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorShellApi/EditorShell.h>
#include <Engine/PendingWorkRegistry.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <EditorViewport/Modes/EditorModeToken.h>
#include <Inspector/InspectorModuleApi.h>
#include <LevelEditor/LevelEditorModuleApi.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainEditor/Tools/TerrainEditorUserSettings.generated.h>
#include <UiFramework/Application/Commands.h>

// TerrainEditor 모듈의 수명 객체다(Docs/Design/Terrain 5.7절 TN2d4c3): Startup이 셸의 편집 World
// 서비스 목록에 지형 병합 서비스(TerrainEditorWorldService)를 등록하고, Shutdown이 등록 토큰을
// 놓는다. 칠한 구멍이 보이지 않으면 셸 알림을 띄운다(14.7.4절). 지형 편집 모드와 그 명령 셋(7.9.4절
// — 단축키 설정 화면에 보인다), 지형 보기 메뉴(7.9.7절)도 레벨 편집기에 등록한다. 창 없이 높이
// 파일을 주고받는 명령 둘(8.9.8절), grass map을 만드는 명령(6.8.2절)과 Build 메뉴의 항목(6.8.5절)은
// 셸에 등록한다. 셸 뒤에 싣는 에디터 기능 모듈이다(LoadingPhase
// PostEngineInit — Rocks Strata StrataFeatureModules).
namespace rocks {

namespace {

class TerrainEditorModule final : public ModuleImplementation {
public:
    // 사용자 설정(설정 화면의 Terrain Editor 절과 도구 값의 저장 자리 — 7.9.4절)과 render target
    // 콘솔 명령(17.6절)을 등록한다.
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        auto registered = context.RegisterSettings<TerrainEditorUserSettings>();
        return registered ? RegisterTerrainTargetCommands(context) : Move(registered);
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* shell = context.Loader().Find<editor::EditorShell>(editor::EditorShell::ModuleName);
        if (shell == nullptr) {
            Log::Error(LogTerrainEditor, "The terrain editor needs the shell module {Module}",
                       StringView(editor::EditorShell::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto* levelEditor = context.Loader().Find<editor::LevelEditorModuleApi>(
            editor::LevelEditorModuleApi::ModuleName);
        if (levelEditor == nullptr) {
            Log::Error(LogTerrainEditor, "The terrain editor needs the module {Module}",
                       StringView(editor::LevelEditorModuleApi::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (auto registered = RegisterCommands(*shell, context); !registered) {
            Log::Error(LogTerrainEditor,
                       "The terrain editor commands could not be registered: {Error}",
                       ErrorCodeName(registered.Error()));
            return registered;
        }

        if (auto registered = layerInfoKind_.Register(shell->AssetKinds(), shell->Extensions(),
                                                      shell->Notifications(), context.Lease());
            !registered) {
            Log::Error(LogTerrainEditor,
                       "The terrain layer info asset kind could not be registered: {Error}",
                       ErrorCodeName(registered.Error()));
            return registered;
        }

        auto made = UniquePtr<TerrainEditorWorldService>::TryMake(TerrainAllocator(),
                                                                  shell->WorldServices());
        if (!made) {
            Log::Error(LogTerrainEditor, "The terrain merge service could not be made: {Error}",
                       ErrorCodeName(made.Error()));
            return Result<void>::Failure(made.Error());
        }

        auto notice =
            UniquePtr<TerrainEditorHoleNotice>::TryMake(TerrainAllocator(), shell->Notifications());
        if (!notice) {
            Log::Error(LogTerrainEditor, "The terrain hole notice could not be made: {Error}",
                       ErrorCodeName(notice.Error()));
            return Result<void>::Failure(notice.Error());
        }

        TerrainEditorHoleNotice* shown = notice.Value().Get();
        made.Value()->SetOnInvisibleHoles(
            Delegate<void()>::CreateLambda([shown]() noexcept { shown->Show(); }));
        auto token = made.Value()->Register(context.Lease());
        if (!token) {
            Log::Error(LogTerrainEditor,
                       "The terrain merge service could not be registered: {Error}",
                       ErrorCodeName(token.Error()));
            return Result<void>::Failure(token.Error());
        }

        if (auto attached = AttachGrassRenderer(*shell, context, *made.Value()); !attached) {
            Log::Error(LogTerrainEditor, "The terrain grass renderer could not be made: {Error}",
                       ErrorCodeName(attached.Error()));
            return attached;
        }

        notice_ = Move(notice.Value());
        service_ = Move(made.Value());
        token_ = Move(token.Value());
        if (auto registered = RegisterCommandlets(*shell, context); !registered) {
            Log::Error(LogTerrainEditor,
                       "The terrain command line tools could not be registered: {Error}",
                       ErrorCodeName(registered.Error()));
            return registered;
        }

        if (auto attached = AttachRenderTargets(*shell, context); !attached) {
            Log::Error(LogTerrainEditor,
                       "The terrain render target commands could not be attached: {Error}",
                       ErrorCodeName(attached.Error()));
            return attached;
        }

        if (auto registered = RegisterMode(*shell, levelEditor->Modes(), context); !registered) {
            return registered;
        }

        return RegisterDetails(*shell, levelEditor->Modes(), context);
    }

    void Shutdown() noexcept override {
        // 새로 짓는 Inspector가 끝난 모드를 보지 않게 배치를 먼저 뗀다.
        patchDetails_.Reset();
        brushDetails_.Reset();
        proxyDetails_.Reset();
        splineDetails_.Reset();
        // 모드를 먼저 끝낸다(서비스와 명령을 쓴다). 그 뒤 서비스 토큰을 놓고(열린 World의 처리기를
        // 뗀다) 서비스를 부순다.
        buildMenu_.Reset();
        viewMenu_.Reset();
        modeToken_.Reset();
        grassToken_.Reset();
        exportToken_.Reset();
        importToken_.Reset();
        renderTargets_.Reset();
        token_.Reset();
        service_.Reset();
        grassRenderer_.Reset();
        grassDriver_.Reset();
        notice_.Reset();
        layerInfoKind_.Release();
        commandsToken_.Reset();
    }

private:
    Result<void> RegisterCommands(editor::EditorShell& shell,
                                  ModuleStartContext& context) noexcept {
        if (auto defined = DefineTerrainEditCommands(commandSet_); !defined) {
            return defined;
        }

        auto token =
            shell.Commands().RegisterSet(TerrainEditCommandSetName, commandSet_, context.Lease());
        if (!token) {
            return Result<void>::Failure(token.Error());
        }

        commandsToken_ = Move(token.Value());
        return Result<void>::Success();
    }

    // 편집 World의 grass map을 셸의 장면으로 그리게 한다(6.8.2절 "그리는 쪽"). 셸이 장치를 열기
    // 전과 장면이 없는 명령에서는 그릴 수 없다고 답한다.
    Result<void> AttachGrassRenderer(editor::EditorShell& shell, ModuleStartContext& context,
                                     TerrainEditorWorldService& service) noexcept {
        auto driver = UniquePtr<TerrainShellSceneDriver>::TryMake(
            TerrainAllocator(), shell.Extensions(), context.Services().Find<PendingWorkRegistry>());
        if (!driver) {
            return Result<void>::Failure(driver.Error());
        }

        auto renderer =
            UniquePtr<TerrainSceneGrassRenderer>::TryMake(TerrainAllocator(), *driver.Value());
        if (!renderer) {
            return Result<void>::Failure(renderer.Error());
        }

        grassDriver_ = Move(driver.Value());
        grassRenderer_ = Move(renderer.Value());
        service.SetGrassRenderer(grassRenderer_.Get());
        return Result<void>::Success();
    }

    // 콘솔 명령으로 지형과 render target 사이에서 값을 주고받게 한다(17.7절).
    Result<void> AttachRenderTargets(editor::EditorShell& shell,
                                     ModuleStartContext& context) noexcept {
        auto made = UniquePtr<TerrainTargetShell>::TryMake(TerrainAllocator(), *service_,
                                                           shell.Extensions());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        renderTargets_ = Move(made.Value());
        return renderTargets_->Register(context.Lease());
    }

    // 창 없이 부르는 명령들을 더한다. 등록한 서비스를 쓴다.
    Result<void> RegisterCommandlets(editor::EditorShell& shell,
                                     ModuleStartContext& context) noexcept {
        using Run = editor::CommandletExtension::Run;
        const auto readFile = [this](editor::ShellCommandletContext& commandlet,
                                     Span<const StringView> args) noexcept {
            return RunTerrainImportCommand(*service_, commandlet, args);
        };
        const auto writeFile = [this](editor::ShellCommandletContext& commandlet,
                                      Span<const StringView> args) noexcept {
            return RunTerrainExportCommand(*service_, commandlet, args);
        };
        auto imports = shell.Extensions().RegisterCommandlet({.name = TerrainImportCommandName,
                                                              .run = Run::CreateLambda(readFile),
                                                              .lease = context.Lease()});
        if (!imports) {
            return Result<void>::Failure(imports.Error());
        }

        importToken_ = Move(imports.Value());
        auto exports = shell.Extensions().RegisterCommandlet({.name = TerrainExportCommandName,
                                                              .run = Run::CreateLambda(writeFile),
                                                              .lease = context.Lease()});
        if (!exports) {
            return Result<void>::Failure(exports.Error());
        }

        exportToken_ = Move(exports.Value());
        const auto buildGrass = [this](editor::ShellCommandletContext& commandlet,
                                       Span<const StringView> args) noexcept {
            return RunTerrainGrassCommand(*service_, commandlet, args);
        };
        auto grass = shell.Extensions().RegisterCommandlet({.name = TerrainGrassCommandName,
                                                            .run = Run::CreateLambda(buildGrass),
                                                            .needsScene = true,
                                                            .lease = context.Lease()});
        if (!grass) {
            return Result<void>::Failure(grass.Error());
        }

        grassToken_ = Move(grass.Value());
        return Result<void>::Success();
    }

    // 지형 편집 모드, 보기 메뉴, Build 메뉴의 항목을 더한다. 실패해도 먼저 한 등록은 토큰이
    // 부서지며 걷힌다.
    Result<void> RegisterMode(editor::EditorShell& shell, editor::EditorModeManager& modes,
                              ModuleStartContext& context) noexcept {
        service_->SetOnViewModeChanged(
            Delegate<void()>::CreateLambda([&modes]() noexcept { modes.RequestUpdate(); }));
        // 레벨이 그대로인 채 바뀌는 상태(갱신 중, 스크립트의 실패)를 패널이 보게 한다.
        service_->SetOnBrushStatusChanged(
            Delegate<void()>::CreateLambda([&modes]() noexcept { modes.RequestUpdate(); }));
        auto token = RegisterTerrainEditMode(modes, *service_, context.Lease());
        if (!token) {
            Log::Error(LogTerrainEditor, "The terrain edit mode could not be registered: {Error}",
                       ErrorCodeName(token.Error()));
            return Result<void>::Failure(token.Error());
        }

        modeToken_ = Move(token.Value());
        auto added = viewMenu_.Register(shell.Menus(), modes, context.Lease());
        if (!added) {
            Log::Error(LogTerrainEditor, "The terrain view menu could not be registered: {Error}",
                       ErrorCodeName(added.Error()));
            return added;
        }

        editor::ShellExtensions* extensions = &shell.Extensions();
        added =
            buildMenu_.Register(shell.Menus(),
                                {.modes = &modes,
                                 .service = service_.Get(),
                                 .notifications = &shell.Notifications(),
                                 .services = Delegate<const editor::PanelServices*()>::CreateLambda(
                                     [extensions]() noexcept { return extensions->Services(); })},
                                context.Lease());
        if (!added) {
            Log::Error(LogTerrainEditor, "The terrain build menu could not be registered: {Error}",
                       ErrorCodeName(added.Error()));
        }

        return added;
    }

    // 고른 spline의 Inspector 줄(8.12.6절), 지형 Actor의 배치(9.8.5절), 패치의 배치(15.11절),
    // 스크립트 brush의 배치(18.10.3절)를 더한다.
    Result<void> RegisterDetails(editor::EditorShell& shell, editor::EditorModeManager& modes,
                                 ModuleStartContext& context) noexcept {
        auto* inspector = context.Loader().Find<editor::InspectorModuleApi>(
            editor::InspectorModuleApi::ModuleName);
        if (inspector == nullptr) {
            Log::Error(LogTerrainEditor, "The terrain editor needs the module {Module}",
                       StringView(editor::InspectorModuleApi::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto made =
            SharedPtr<TerrainSplineDetails>::TryMake(TerrainAllocator(), TerrainAllocator(), modes);
        auto added = made ? made.Value()->Register(inspector->ClassLayouts())
                          : Result<void>::Failure(made.Error());
        if (!added) {
            Log::Error(LogTerrainEditor,
                       "The terrain spline details could not be registered: {Error}",
                       ErrorCodeName(added.Error()));
            return added;
        }

        splineDetails_ = Move(made.Value());
        auto proxy = SharedPtr<TerrainProxyDetails>::TryMake(TerrainAllocator(), TerrainAllocator(),
                                                             *service_);
        added = proxy ? proxy.Value()->Register(inspector->ClassLayouts())
                      : Result<void>::Failure(proxy.Error());
        if (!added) {
            Log::Error(LogTerrainEditor,
                       "The terrain actor details could not be registered: {Error}",
                       ErrorCodeName(added.Error()));
            return added;
        }

        proxyDetails_ = Move(proxy.Value());
        auto patch = SharedPtr<TerrainPatchDetails>::TryMake(TerrainAllocator(), TerrainAllocator(),
                                                             *service_, shell.Notifications());
        added = patch ? patch.Value()->Register(inspector->ClassLayouts())
                      : Result<void>::Failure(patch.Error());
        if (!added) {
            Log::Error(LogTerrainEditor,
                       "The terrain patch details could not be registered: {Error}",
                       ErrorCodeName(added.Error()));
            return added;
        }

        patchDetails_ = Move(patch.Value());
        auto brush = SharedPtr<TerrainBrushDetails>::TryMake(TerrainAllocator(), TerrainAllocator(),
                                                             *service_);
        added = brush ? brush.Value()->Register(inspector->ClassLayouts())
                      : Result<void>::Failure(brush.Error());
        if (!added) {
            Log::Error(LogTerrainEditor,
                       "The script brush details could not be registered: {Error}",
                       ErrorCodeName(added.Error()));
            return added;
        }

        brushDetails_ = Move(brush.Value());
        return added;
    }

    SystemAllocator allocator_;
    // 토큰이 등록을 푼 뒤 부서진다.
    ui::CommandSet commandSet_{allocator_};
    editor::CommandSetToken commandsToken_;
    TerrainLayerInfoKind layerInfoKind_;
    // 서비스의 콜백이 부르므로 서비스보다 먼저 선언된다.
    UniquePtr<TerrainEditorHoleNotice> notice_;
    // 서비스가 그리는 쪽을 빌린다.
    UniquePtr<TerrainShellSceneDriver> grassDriver_;
    UniquePtr<TerrainSceneGrassRenderer> grassRenderer_;
    // 서비스가 토큰보다 먼저 선언된다(소멸은 거꾸로 — 토큰이 등록을 푼 뒤 서비스가 부서진다).
    UniquePtr<TerrainEditorWorldService> service_;
    editor::EditorWorldServiceToken token_;
    // 서비스를 쓴다.
    UniquePtr<TerrainTargetShell> renderTargets_;
    // 명령도 서비스를 쓴다.
    editor::ShellExtensionToken importToken_;
    editor::ShellExtensionToken exportToken_;
    editor::ShellExtensionToken grassToken_;
    // 모드는 서비스와 명령 셋을 쓴다.
    editor::EditorModeToken modeToken_;
    TerrainViewMenu viewMenu_;
    TerrainBuildMenu buildMenu_;
    SharedPtr<TerrainSplineDetails> splineDetails_;
    SharedPtr<TerrainProxyDetails> proxyDetails_;
    SharedPtr<TerrainPatchDetails> patchDetails_;
    SharedPtr<TerrainBrushDetails> brushDetails_;
};

} // namespace

} // namespace rocks

// TerrainEditor 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::TerrainEditorModule, TerrainEditor)

#else

// 에디터 데이터가 없는 빌드의 진입점이다(병합 서비스가 없다).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, TerrainEditor)

#endif // ROCKS_WITH_EDITOR_DATA
