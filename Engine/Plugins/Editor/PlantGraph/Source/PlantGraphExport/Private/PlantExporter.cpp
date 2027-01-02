#include <PlantGraphExport/PlantExporter.h>
#include <PlantGraphExport/PlantExportJob.h>

namespace rocks::plant {

Result<void> ExportPlantGraphs(AssetService& service, const AssetDatabaseLock* lock,
                               Span<const AssetId> graphs, const PlantExportOptions& options,
                               Array<PlantExportItem>& items) noexcept {
    PlantExportJob job(service, lock, options, items);
    if (auto started = job.Start(graphs); !started) {
        return started;
    }

    while (!job.IsDone()) {
        if (job.NeedsWork()) {
            job.Work();
        } else if (auto step = job.Advance(); !step) {
            return step;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::plant
