// 잎을 놓는 노드(Docs/Design/Foliage 17.11절).
#include "PlantFoliageNodes.h"

#include "PlantNodeMeshes.h"

#include <PlantGraph/Nodes/PlantFoliagePaletteSettings.generated.h>
#include <PlantGraphTools/Distribution/PlantFoliagePlacing.h>

namespace rocks::plant {

namespace {

Result<void> CopyPaletteEntry(const PlantPaletteEntry& entry, PlantPalette& palette) noexcept {
    PlantPaletteEntry copy(palette.entries.GetAllocator());
    if (auto copied = copy.TryCopyFrom(entry); !copied) {
        return copied;
    }

    return palette.entries.TryPushBack(Move(copy));
}

} // namespace

Result<void> PlantPaletteWork::Load(const PlantSettingsSource& source) noexcept {
    PlantFoliagePaletteSettings settings(source.allocator);
    if (auto loaded = LoadPlantSettings(source, settings); !loaded) {
        return loaded;
    }

    PlantNodeMeshes meshes(source, NumericLimits<usize>::Max());
    for (const PlantPaletteEntry& entry : settings.entries) {
        // 메시를 아직 고르지 않은 줄은 없는 것으로 본다.
        if (!entry.isMask && entry.mesh.IsNull()) {
            continue;
        }

        if (!entry.isMask) {
            SharedPtr<const PlantSourceMesh> mesh;
            if (auto taken = meshes.Take(entry.mesh, mesh); !taken) {
                return taken;
            }

            if (mesh && mesh->TriangleCount() == 0) {
                return meshes.Fail(ErrorCode::InvalidArgument);
            }
        }

        if (auto copied = CopyPaletteEntry(entry, palette_); !copied) {
            return copied;
        }
    }

    return meshes.Finish(outsideHash_);
}

Result<PlantValue> PlantPaletteWork::Run(PlantNodeCall& call) const noexcept {
    PlantPalette palette(call.allocator);
    for (const PlantPaletteEntry& entry : palette_.entries) {
        if (auto copied = CopyPaletteEntry(entry, palette); !copied) {
            return Result<PlantValue>::Failure(copied.Error());
        }
    }

    return PlantValue::FromPalette(call.allocator, Move(palette));
}

Result<PlantValue> RunFoliageDistributor(const PlantFoliageDistributorSettings& settings,
                                         PlantNodeCall& call) noexcept {
    using Out = Result<PlantValue>;
    const PlantValue& plant = *call.Find(FoliageDistributorMeshPin);
    const PlantPalette& palette = call.Find(FoliageDistributorPalettePin)->Palette();
    if (!palette.HasMesh()) {
        auto warned = call.warnings.TryPushBack({.kind = PlantGraphProblemKind::EmptyPalette});
        return warned ? Out::Success(plant) : Out::Failure(warned.Error());
    }

    PlantFoliageDistributorSettings applied(call.allocator);
    auto done = applied.TryCopyFrom(settings);
    for (const PlantNodeInput& input : call.inputs) {
        if (done && input.pin > FoliageDistributorPalettePin) {
            done = input.value.DistributionLayer().ApplyTo(applied.distribution);
        }
    }

    PlantFoliage foliage(call.allocator);
    if (done && plant.Foliage() != nullptr) {
        done = foliage.CopyFrom(*plant.Foliage());
    }

    if (done) {
        const PlantBody& body = plant.Body();
        const PlantSiteSource source{body.skeleton, plant.BodyTree(), body.baseRadii.View()};
        done = PlacePlantFoliage(applied, palette, source, call.scheduler, foliage, call.cancel);
        call.fault = done ? PlantSkeletonFault::None : FaultOfPlantWork(done.Error());
    }

    return done ? plant.WithFoliage(call.allocator, Move(foliage)) : Out::Failure(done.Error());
}

Result<void> ApplyPlantLayer(const PlantParametricSettings& from,
                             PlantDistributionSettings& to) noexcept {
    return to.parametric.TryCopyFrom(from);
}

Result<void> ApplyPlantLayer(const PlantHormoneSettings& from,
                             PlantDistributionSettings& to) noexcept {
    return to.hormone.TryCopyFrom(from);
}

Result<void> ApplyPlantLayer(const PlantOrientationSettings& from,
                             PlantDistributionSettings& to) noexcept {
    return to.orientation.TryCopyFrom(from);
}

Result<void> ApplyPlantLayer(const PlantConditionSettings& from,
                             PlantDistributionSettings& to) noexcept {
    to.conditions = from;
    return Result<void>::Success();
}

} // namespace rocks::plant
