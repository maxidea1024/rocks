#include "ShellCommandletRun.h"

#include "ShellAssets.h"
#include "ShellLevelConfig.h"
#include "ShellOuterSubsystems.h"
#include "ShellSparksEditScripts.h"
#include "ShellTags.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/ShellCommandletContext.h>
#include <EditorFramework/Shell/ShellExtensions.h>

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/ScopeExit.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ScriptLevelHooks/ScriptAssetIndexLookup.h>
#include <World/WorldSubsystemCatalog.h>

namespace rocks::editor {

namespace {

// 명령을 부르기 전에 실패한 종료 코드다(40.14절 6).
constexpr int32 ShellCommandletFailed = 1;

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

    // 만드는 순서와 부수는 순서는 RunWindows와 같다(EditorFrameworkModule.cpp).
    Allocator& allocator = *args.allocator;
    ShellAssets assets(allocator, *args.modules,
                       args.settings != nullptr ? args.settings->Names() : nullptr);
    if (auto opened = assets.Open(args.projectDirectory, args.settings); !opened) {
        return Result<int32>::Success(ShellCommandletFailed);
    }

    ShellTags tags(allocator);
    // 사전 없이 레벨을 열면 태그를 쓰는 값이 다르게 풀린다. 고친 결과를 저장할 명령이므로 계속하지
    // 않는다. 원인은 ShellTags가 남긴다.
    if (auto started = tags.Start(assets.Session().Layout()); !started) {
        return Result<int32>::Success(ShellCommandletFailed);
    }

    ShellOuterSubsystems outerSubsystems(allocator);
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
    // 장면 연결이 없어 AssetManager도 없다. 프로그램은 링크되고, 실행 중 로드만 실패한다.
    sparks.Start({.projectDirectory = args.projectDirectory,
                  .projectName = args.projectName,
                  .configuration = args.buildConfiguration},
                 assets.Session().Layout(), {.manager = nullptr, .lookup = &sparksAssets},
                 {.hooks = &assets.Hooks(),
                  .types = &assets.Types(),
                  .tags = tags.Dictionary(),
                  .settings = args.settings});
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
                                   .output = output};
    return extensions.RunCommandlet(args.name, context, args.arguments);
}

} // namespace rocks::editor
