#include "BakeLightingArguments.h"
#include "BakeLightingRun.h"

#include <IgnisCommandlets/BakeLightingCommandlet.h>

namespace rocks::commandlet_host {

namespace BakeLightingCommandlet_cpp {

namespace {

constexpr StringView Usage =
    "usage: bake-lighting --level=<level>[,<level>...] [options]\n"
    "  Bake the static lighting of levels without the editor and save it. A level is a path such\n"
    "  as /Game/Maps/Main or an AssetId. The first level is the main level; the others are opened\n"
    "  with it, as in the editor.\n"
    "  --only-levels=<level>,...   bake only these levels; the others still cast shadows and "
    "light\n"
    "  --quality=<quality>         Preview, Medium, High or Production, for this bake only\n"
    "  --backend=<backend>         Auto, Cpu or Gpu, for this bake only\n"
    "  --seed=<number>             the random seed, for this bake only\n"
    "  --no-denoise                keep the noise of the lightmaps\n"
    "  --if-stale                  do nothing when the baked lighting matches the scene\n"
    "  --out-only=<folder>         write the result to a folder and do not change the project\n"
    "  --keep-intermediate         keep the intermediate files of a successful bake\n"
    "  --threads=<count>           worker threads (default: all logical processors)\n"
    "  --memory-budget-mib=<size>  the memory budget of the baker\n"
    "  --project=<dir>             the project (default: found from the current folder)\n"
    "  --wait=<seconds>            wait for the project write lock\n"
    "  --progress=console|jsonl, --no-progress, --parent-control\n"
    "exit codes: 0 done, 1 the bake could not start, 2 the computation failed, 3 the result could\n"
    "not be saved, 130 cancelled\n";

} // namespace

} // namespace BakeLightingCommandlet_cpp

Result<int32> RunBakeLightingCommand(void* context, Span<const StringView> args,
                                     CommandletOutput& output) noexcept {
    using namespace BakeLightingCommandlet_cpp;
    const auto* command = static_cast<const BakeLightingCommandContext*>(context);
    if (command == nullptr || command->assets == nullptr) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = *command->assets->allocator;
    BakeLightingArguments arguments(allocator);
    StringView problem;
    auto isValid = ParseBakeLightingArguments(args, arguments, problem);
    if (!isValid) {
        return Result<int32>::Failure(isValid.Error());
    }

    if (!isValid.Value()) {
        auto written = Fail(output, allocator, BakeLightingName, BakeLightingCheckFailed,
                            "invalid argument: {}", problem);
        return written ? Write(output, CommandletStream::Error, Usage, BakeLightingCheckFailed)
                       : Move(written);
    }

    if (arguments.isHelp) {
        return Write(output, CommandletStream::Output, Usage, 0);
    }

    // 게시하지 않으면 프로젝트를 잠그지 않는다.
    EditSession session(*command->assets);
    auto failure = Result<int32>::Success(BakeLightingCheckFailed);
    if (!OpenSession(output, allocator, BakeLightingName, arguments.project,
                     command->assets->engineDirectory, arguments.wait,
                     arguments.outputDirectory.IsEmpty(), session, failure)) {
        return failure;
    }

    BakeLightingRun run(*command, session, arguments, output);
    return run.Run();
}

} // namespace rocks::commandlet_host
