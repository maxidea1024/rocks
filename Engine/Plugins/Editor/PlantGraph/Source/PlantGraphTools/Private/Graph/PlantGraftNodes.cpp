// 작은 나무를 붙이는 노드(Docs/Design/Foliage 17.17절).
#include "PlantGraftNodes.h"

#include <NodeGraph/NodePropertyReader.h>
#include <PlantGraph/Distribution/PlantGraftEntry.generated.h>
#include <PlantGraph/Nodes/PlantGraftPaletteSettings.generated.h>
#include <PlantGraphTools/Distribution/PlantGraftPalette.h>
#include <PlantGraphTools/Distribution/PlantGraftPlacing.h>

namespace rocks::plant {

Result<uint32> OpenGraftPins(Allocator& allocator, Span<const uint8> record) noexcept {
    using Out = Result<uint32>;
    auto reader = nodegraph::NodePropertyReader::Open(
        allocator, record, GeneratedType<PlantGraftPaletteSettings>::Schema());
    if (!reader) {
        return Out::Failure(reader.Error());
    }

    auto stored = reader.Value().Find("entries");
    if (!stored) {
        return Out::Failure(stored.Error());
    }

    // 기본값은 항목 하나다.
    if (!stored.Value()) {
        return Out::Success(1);
    }

    auto entries =
        reader.Value().OpenStructArray("entries", GeneratedType<PlantGraftEntry>::Schema());
    if (!entries) {
        return Out::Failure(entries.Error());
    }

    if (entries.Value().Count() > PlantGraftPaletteSettings::MaxEntries) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    uint32 open = 0;
    for (usize at = 0; at < entries.Value().Count(); ++at) {
        auto entry = entries.Value().Element(at);
        if (!entry) {
            return Out::Failure(entry.Error());
        }

        auto isMask = entry.Value().ReadBool("isMask", false);
        if (!isMask) {
            return Out::Failure(isMask.Error());
        }

        open |= isMask.Value() ? 0u : 1u << at;
    }

    return Out::Success(open);
}

Result<PlantValue> RunGraftPalette(const PlantGraftPaletteSettings& settings,
                                   PlantNodeCall& call) noexcept {
    PlantGraftPalette palette(call.allocator);
    for (usize at = 0; at < settings.entries.Size(); ++at) {
        const PlantGraftEntry& entry = settings.entries[at];
        const PlantValue* const plant = call.Find(static_cast<uint32>(at));
        // 나무를 아직 잇지 않은 줄은 없는 것으로 본다.
        if (!entry.isMask && plant == nullptr) {
            continue;
        }

        if (auto added = palette.items.TryPushBack(
                {.plant = entry.isMask ? PlantValue() : *plant, .conditions = entry.conditions});
            !added) {
            return Result<PlantValue>::Failure(added.Error());
        }
    }

    return PlantValue::FromGraftPalette(call.allocator, Move(palette));
}

Result<PlantValue> RunGraftDistributor(const PlantGraftDistributorSettings& settings,
                                       PlantNodeCall& call) noexcept {
    using Out = Result<PlantValue>;
    const PlantValue& plant = *call.Find(GraftDistributorSkeletonPin);
    Array<PlantGraftSource> sources(call.allocator);
    for (const PlantGraftPaletteItem& item :
         call.Find(GraftDistributorPalettePin)->GraftPalette().items) {
        PlantGraftSource source{.conditions = item.conditions};
        if (!item.plant.IsEmpty()) {
            source.skeleton = &item.plant.Skeleton();
            source.tree = &item.plant.Tree();
        }

        if (auto added = sources.TryPushBack(source); !added) {
            return Out::Failure(added.Error());
        }
    }

    if (!HasPlantToGraft(sources.View())) {
        auto warned = call.warnings.TryPushBack({.kind = PlantGraphProblemKind::EmptyPalette});
        return warned ? Out::Success(plant) : Out::Failure(warned.Error());
    }

    PlantGraftDistributorSettings applied(call.allocator);
    auto done = applied.TryCopyFrom(settings);
    for (const PlantNodeInput& input : call.inputs) {
        if (done && input.pin > GraftDistributorPalettePin) {
            done = input.value.DistributionLayer().ApplyTo(applied.distribution);
        }
    }

    PlantSkeleton result(call.allocator);
    if (done) {
        done = GraftPlants(applied, sources.View(), plant.Skeleton(), plant.Tree(), call.scheduler,
                           result, call.cancel);
        call.fault = done ? PlantSkeletonFault::None : FaultOfPlantWork(done.Error());
    }

    return done ? PlantValue::FromSkeleton(call.allocator, Move(result), call.fault)
                : Out::Failure(done.Error());
}

} // namespace rocks::plant
