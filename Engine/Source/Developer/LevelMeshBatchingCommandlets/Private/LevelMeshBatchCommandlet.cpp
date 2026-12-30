#include "LevelMeshBatchArguments.h"
#include "LevelMeshBatchRun.h"

#include <LevelMeshBatchingCommandlets/LevelMeshBatchCommandlet.h>

namespace rocks::commandlet_host {

namespace LevelMeshBatchCommandlet_cpp {

namespace {

constexpr int32 UsageError = 2;

constexpr StringView Usage =
    "usage: level-mesh-batch --level=<level> --prefab=<prefab> [--check|--force]\n"
    "       level-mesh-batch --update-of=<level|prefab> [--check|--force]\n"
    "                        [--project=<dir>] [--wait=<seconds>]\n"
    "  Batch the static meshes placed in a level into instanced components and save them as a\n"
    "  prefab. A level or prefab is a path such as /Game/Maps/Village or an AssetId.\n"
    "  --level, --prefab  the level to batch and the prefab to write. A prefab path that does\n"
    "                     not exist yet is created. A prefab with other content is refused.\n"
    "  --update-of        batch again every prefab whose result can change with this asset\n"
    "  --check            write nothing; report the prefabs that do not match their level\n"
    "  --force            save even if nothing changed, to undo edits made in the prefab\n"
    "  --project          the project (default: found from the current folder)\n"
    "  --wait             wait for the project write lock\n"
    "  Meshes that cannot be batched are left out and logged as warnings.\n"
    "exit codes: 0 saved or up to date, 1 a batch failed or is out of date (--check), 2 usage\n";

} // namespace

} // namespace LevelMeshBatchCommandlet_cpp

Result<int32> RunLevelMeshBatchCommand(void* context, Span<const StringView> args,
                                       CommandletOutput& output) noexcept {
    using namespace LevelMeshBatchCommandlet_cpp;
    const auto* command = static_cast<const AssetCommandContext*>(context);
    if (command == nullptr) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    LevelMeshBatchArguments arguments;
    if (!ParseLevelMeshBatchArguments(args, arguments)) {
        return Write(output, CommandletStream::Error, Usage, UsageError);
    }

    if (arguments.isHelp) {
        return Write(output, CommandletStream::Output, Usage, 0);
    }

    EditSession session(*command);
    auto failure = Result<int32>::Success(LevelMeshBatchFailed);
    if (!OpenSession(output, *command->allocator, LevelMeshBatchName, arguments.project,
                     command->engineDirectory, arguments.wait, !arguments.isCheck, session,
                     failure)) {
        return failure;
    }

    LevelMeshBatchRun run(session, arguments, output);
    return run.Run();
}

} // namespace rocks::commandlet_host
