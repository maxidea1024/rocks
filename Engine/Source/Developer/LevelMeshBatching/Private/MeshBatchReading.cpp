#include "MeshBatchReading.h"

#include "MeshBatchLog.h"
#include "MeshBatchSources.h"

#include <Core/Diagnostics/Log.h>

namespace rocks::mesh_batch {

namespace {

constexpr StringView BatchingWorldName = "LevelMeshBatching";

} // namespace

Result<void> OpenBatchingWorld(const BatchingWorldInput& input, EditorLevelWorld& out) noexcept {
    EditorLevelWorldDesc desc;
    desc.packages = input.packages;
    desc.types = input.types;
    desc.names = input.names;
    desc.settings = input.settings;
    desc.name = BatchingWorldName;
    desc.context = input.context;
    auto opened = out.Open(desc);
    if (!opened) {
        Log::Error(LogMeshBatch, "The world for mesh batching could not be opened: {Error}",
                   ErrorCodeName(opened.Error()));
    }

    return opened;
}

Result<void> ReadBatches(Allocator& allocator, EditorLevelWorld& world, AssetId source,
                         AssetId containing, MeshBatchSet& out, MeshBatchReport& report,
                         AssetDiagnostic* failure) noexcept {
    SourceCollector collector(allocator, world, report);
    if (auto collected = collector.Collect(source, containing, failure); !collected) {
        return collected;
    }

    if (auto grouped = GroupMeshes(allocator, collector.Meshes(), out); !grouped) {
        return grouped;
    }

    report.batches = static_cast<uint32>(out.batches.Size());
    report.instances = out.instances;
    return Result<void>::Success();
}

void ClearReport(MeshBatchReport& report) noexcept {
    report.sourceComponents = 0;
    report.batches = 0;
    report.instances = 0;
    report.skipped.Clear();
    report.reduced.Clear();
    report.isUpToDate = false;
    report.hasNothingToBatch = false;
}

} // namespace rocks::mesh_batch
