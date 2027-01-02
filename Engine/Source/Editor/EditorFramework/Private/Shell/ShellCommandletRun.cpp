#include "ShellCommandletRun.h"

#include "ShellAssetSource.h"
#include "ShellAssets.h"
#include "ShellLevelConfig.h"
#include "ShellOuterSubsystems.h"
#include "ShellPlugins.h"
#include "ShellSparksEditScripts.h"
#include "ShellTags.h"
#include "ShellTryoutSparks.h"
#include "../Rendering/EditorLaneProcessor.h"
#include "../Rendering/ShellDevice.h"
#include "../Rendering/ShellRenderLane.h"
#include "../Rendering/ShellSceneConnection.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorFramework/Shell/ShellCommandletContext.h>
#include <EditorFramework/Shell/ShellExtensions.h>

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/ScopeExit.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ScriptGame/ScriptBridgeCatalog.h>
#include <ScriptLevelHooks/ScriptAssetIndexLookup.h>
#include <World/WorldSubsystemCatalog.h>

namespace rocks::editor {

namespace {

// 명령을 부르기 전에 실패한 종료 코드다(40.14절 6).
constexpr int32 ShellCommandletFailed = 1;

// 장면을 그리는 명령의 장치, 렌더 lane, 장면 렌더 서비스다(55.3.1절). 멤버의 역순으로 닫힌다.
struct CommandletSceneRendering {
    UniquePtr<graphics::Device> device;
    UniquePtr<ShellRenderLane> lane;
    UniquePtr<ShellSceneRendering> scenes;

    // 장치를 만들고 lane을 시작한다. 까닭은 Error로 남긴다.
    Result<void> Open(const ShellCommandletArgs& args) noexcept {
        Allocator& allocator = *args.allocator;
        auto created = CreateShellDevice(allocator, *args.modules, args.graphicsBackend, {});
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        device = Move(created.Value());
        auto made = UniquePtr<ShellRenderLane>::TryMake(allocator, allocator, *device);
        if (!made) {
            return ReportAllocation(made.Error());
        }

        lane = Move(made.Value());
        if (auto started = lane->Start(*args.modules); !started) {
            return started;
        }

        auto rendering = UniquePtr<ShellSceneRendering>::TryMake(
            allocator, allocator, lane->Lane(), *device, lane->Processor().Scenes(), lane->Ui());
        if (!rendering) {
            return ReportAllocation(rendering.Error());
        }

        scenes = Move(rendering.Value());
        return Result<void>::Success();
    }

    static Result<void> ReportAllocation(ErrorCode error) noexcept {
        Log::Error(LogEditorFramework, "The scene of a command could not be allocated ({Error})",
                   ErrorCodeName(error));
        return Result<void>::Failure(error);
    }
};

} // namespace

Result<int32> RunShellCommandlet(const ShellCommandletArgs& args, CommandletOutput& output,
                                 ShellExtensions& extensions, EditorNotifications& notifications,
                                 EditorWorldServices& worldServices) noexcept {
    if (args.allocator == nullptr || args.modules == nullptr) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    if (!extensions.HasCommandlet(args.name)) {
        return Result<int32>::Failure(ErrorCode::NotFound);
    }

    // 만드는 순서와 부수는 순서는 RunOnDevice, RunWindows와 같다(EditorFrameworkModule.cpp).
    Allocator& allocator = *args.allocator;
    const bool needsScene = extensions.CommandletNeedsScene(args.name);
    CommandletSceneRendering rendering;
    if (needsScene) {
        if (auto opened = rendering.Open(args); !opened) {
            return Result<int32>::Success(ShellCommandletFailed);
        }
    }

    extensions.AttachScenes(rendering.scenes.Get());
    ROCKS_ON_SCOPE_EXIT {
        extensions.AttachScenes(nullptr);
    };
    ShellAssets assets(allocator, *args.modules,
                       args.settings != nullptr ? args.settings->Names() : nullptr);
    if (auto opened = assets.Open(args.projectDirectory, args.settings); !opened) {
        return Result<int32>::Success(ShellCommandletFailed);
    }

    ShellPlugins plugins;
    if (auto opened = plugins.Open(assets.Session().Layout(), args.modules->Services()); !opened) {
        return Result<int32>::Success(ShellCommandletFailed);
    }

    ShellTags tags(allocator);
    // 사전 없이 레벨을 열면 태그를 쓰는 값이 다르게 풀린다. 고친 결과를 저장할 명령이므로 계속하지
    // 않는다. 원인은 ShellTags가 남긴다.
    if (auto started = tags.Start(assets.Session().Layout(), plugins.Set()); !started) {
        return Result<int32>::Success(ShellCommandletFailed);
    }

    UniquePtr<ShellAssetSource> assetSource;
    ShellOuterSubsystems outerSubsystems(allocator);
    UniquePtr<ShellSceneConnection> sceneConnection;
    if (needsScene) {
        auto source = UniquePtr<ShellAssetSource>::TryMake(allocator, allocator, *args.modules,
                                                           assets.Session(), assets.Types(),
                                                           assets.Names(), notifications);
        // 명령은 게임 화면의 글자를 그리지 않으므로 글꼴 없이 세운다.
        auto connection = UniquePtr<ShellSceneConnection>::TryMake(
            allocator, allocator, *args.modules, assets.Types(), assets.Names(), *rendering.scenes,
            outerSubsystems, nullptr);
        if (!source || !connection) {
            (void)CommandletSceneRendering::ReportAllocation(!source ? source.Error()
                                                                     : connection.Error());
            return Result<int32>::Success(ShellCommandletFailed);
        }

        assetSource = Move(source.Value());
        sceneConnection = Move(connection.Value());
    }

    const ScriptAssetIndexLookup sparksAssets(allocator, assets.Session().Service().Index());
    ShellSparksEditScripts sparks(allocator, outerSubsystems, notifications);
    EditorLevelSession levels(
        allocator,
        MakeShellLevelConfig(
            assets, {.subsystemCatalog = args.modules->Services().Find<WorldSubsystemCatalog>(),
                     .settings = args.settings,
                     .outerSubsystems = outerSubsystems.Lookup(),
                     .worldEnded = sparks.WorldEndHook(),
                     .worldServices = &worldServices,
                     .tags = tags.Dictionary()}));
    assets.Session().SetPackageCloser(&levels);
    // Sparks 클래스가 든 에셋과 레벨은 편집 화면과 같은 프로그램으로 쿠킹하고 연다.
    const ShellTryoutScripts scripts{.projectDirectory = args.projectDirectory,
                                     .projectName = args.projectName,
                                     .configuration = args.buildConfiguration};
    // 장면 연결은 레벨이 열리기 전에 선다(37.13절 1).
    if (needsScene) {
        assetSource->Start(args.settings, args.graphicsBackend, plugins.Set(), scripts);
        sceneConnection->Start(*assetSource, levels);
        if (!sceneConnection->IsRunning()) {
            Log::Error(LogEditorFramework,
                       "The command {Command} draws the level, but the scene connection did not "
                       "start; the command is not run",
                       args.name);
            assets.Session().SetPackageCloser(nullptr);
            return Result<int32>::Success(ShellCommandletFailed);
        }

        rendering.scenes->SetAssetUpdate(
            ShellSceneRendering::AssetUpdate::CreateLambda(
                [source = assetSource.Get(), connection = sceneConnection.Get()]() noexcept {
                    source->Tick();
                    connection->PumpAssets();
                }),
            {});
    }

    ROCKS_ON_SCOPE_EXIT {
        if (rendering.scenes) {
            rendering.scenes->SetAssetUpdate({}, {});
        }
    };
    // 장면 연결이 없으면 AssetManager도 없다. 프로그램은 링크되고, 실행 중 로드만 실패한다.
    sparks.Start(scripts, assets.Session().Layout(), plugins.Set(),
                 {.manager = sceneConnection ? sceneConnection->Manager() : nullptr,
                  .lookup = &sparksAssets,
                  .catalog = args.modules->Services().Find<ScriptBridgeCatalog>()},
                 {.types = &assets.Types(), .tags = tags.Dictionary(), .settings = args.settings});
    ROCKS_ON_SCOPE_EXIT {
        sparks.BeginShutdown();
        if (auto closed = levels.Close(true); !closed) {
            Log::Warning(LogEditorFramework,
                         "The level of the command {Command} could not be closed ({Error})",
                         args.name, ErrorCodeName(closed.Error()));
        }

        assets.Session().SetPackageCloser(nullptr);
    };
    ShellCommandletContext context{.allocator = allocator,
                                   .assets = assets.Session(),
                                   .levels = levels,
                                   .worldServices = worldServices,
                                   .output = output,
                                   .scenes = rendering.scenes.Get(),
                                   .isStopRequested = args.isStopRequested};
    return extensions.RunCommandlet(args.name, context, args.arguments);
}

} // namespace rocks::editor
