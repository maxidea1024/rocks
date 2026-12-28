#include "ClipRetargetArguments.h"
#include "ClipRetargetExitCode.h"
#include "ClipRetargetRun.h"

#include <PoseRetargetCommandlets/ClipRetargetCommandlet.h>

namespace rocks::commandlet_host {

namespace ClipRetargetCommandlet_cpp {

namespace {

constexpr int32 UsageError = 2;

constexpr StringView Usage =
    "usage: clip-retarget --retarget=<asset> --source-mesh=<asset> --target-mesh=<asset>\n"
    "                     [options] <asset or folder>...\n"
    "  Make animation clips and compositions for another mesh. An asset is a path such as\n"
    "  /Game/Human/Walk or an AssetId. A folder stands for the clips and compositions below it;\n"
    "  those that do not use the skeleton of the source mesh are skipped. End a path with / to\n"
    "  name a folder that has the same name as an asset.\n"
    "  --retarget         the retarget asset\n"
    "  --source-mesh      the mesh the clips were made for\n"
    "  --target-mesh      the mesh to make clips for\n"
    "  --folder           where to put the new assets (default: beside the originals)\n"
    "  --replace-from, --replace-to\n"
    "                     replace this text in the names; without --replace-to it is removed\n"
    "  --prefix, --suffix text to put around the names\n"
    "  --profile          a profile to use instead of the default ones; can be repeated.\n"
    "                     --profile=none uses no profile\n"
    "  --game-value       <name>=<value>, the same for every frame; can be repeated. The value is\n"
    "                     0.5, true or false, x,y,z or pitch,yaw,roll in degrees\n"
    "  --keep-all-bones   keep the tracks of the bones that do not move\n"
    "  --overwrite        replace the assets that are already there\n"
    "  --check            write nothing; show what would be made\n"
    "  --project          the project (default: found from the current folder)\n"
    "  --wait             seconds to wait for the project write lock\n"
    "exit codes: 0 everything is made, 1 something cannot be made or nothing was left to make,\n"
    "            2 usage\n";

} // namespace

} // namespace ClipRetargetCommandlet_cpp

Result<int32> RunClipRetargetCommand(void* context, Span<const StringView> args,
                                     CommandletOutput& output) noexcept {
    using namespace ClipRetargetCommandlet_cpp;
    const auto* command = static_cast<const AssetCommandContext*>(context);
    if (command == nullptr) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    ClipRetargetArguments arguments(*command->allocator);
    auto parsed = ParseClipRetargetArguments(args, arguments);
    if (!parsed) {
        return Result<int32>::Failure(parsed.Error());
    }

    if (!parsed.Value()) {
        return Write(output, CommandletStream::Error, Usage, UsageError);
    }

    if (arguments.isHelp) {
        return Write(output, CommandletStream::Output, Usage, 0);
    }

    EditSession session(*command);
    auto failure = Result<int32>::Success(ClipRetargetFailed);
    if (!OpenSession(output, *command->allocator, ClipRetargetName, arguments.project,
                     command->engineDirectory, arguments.wait, !arguments.isCheck, session,
                     failure)) {
        return failure;
    }

    ClipRetargetRun run(session, arguments, output);
    return run.Run();
}

} // namespace rocks::commandlet_host
