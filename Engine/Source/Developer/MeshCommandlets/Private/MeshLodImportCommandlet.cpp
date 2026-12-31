#include "MeshLodImportArguments.h"
#include "MeshLodImportRun.h"

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <MeshCommandlets/MeshLodImportCommandlet.h>

namespace rocks::commandlet_host {

namespace {

constexpr int32 UsageError = 2;

constexpr StringView Usage =
    "usage: asset-import-lod <path|AssetId> <lod> <source> [--project=<dir>] [--wait=<seconds>]\n"
    "  Read a mesh file into LOD <lod> of a static mesh and save the mesh. When <lod> is the\n"
    "  number of LODs the mesh has, the LOD is added; a smaller number replaces that LOD and\n"
    "  keeps its screen size, its build settings and the values of the sections with the same\n"
    "  names. LOD 0 is the mesh itself: use asset-reimport. Set the screen size with asset-set\n"
    "  (autoComputeLodScreenSize, sourceLods[1].screenSize). Skeletal meshes are not supported.\n"
    "  Prints '<path> <AssetId>'. Takes the project write lock; --wait waits up to that many\n"
    "  seconds (0-86400) for it.\n";

} // namespace

Result<int32> RunMeshLodImportCommand(void* context, Span<const StringView> args,
                                      CommandletOutput& output) noexcept {
    const auto* command = static_cast<const MeshLodCommandContext*>(context);
    if (command == nullptr || command->assets == nullptr) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    MeshLodImportArguments arguments;
    if (!ParseMeshLodImportArguments(args, arguments)) {
        return Write(output, CommandletStream::Error, Usage, UsageError);
    }

    if (arguments.isHelp) {
        return Write(output, CommandletStream::Output, Usage, 0);
    }

    const AssetCommandContext& assets = *command->assets;
    EditSession session(assets);
    auto failure = Result<int32>::Success(1);
    if (!OpenSession(output, *assets.allocator, MeshLodImportName, arguments.project,
                     assets.engineDirectory, arguments.wait, true, session, failure)) {
        return failure;
    }

    MeshLodImportRun run(session, command->readerModules, arguments, output);
    return run.Run();
}

} // namespace rocks::commandlet_host
