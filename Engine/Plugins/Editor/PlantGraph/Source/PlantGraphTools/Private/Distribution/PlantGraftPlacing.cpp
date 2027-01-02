// 가지에 작은 나무 붙이기(Docs/Design/Foliage 17.17절, 17.18절 — UE FPVGraft).
#include "../Edits/PlantMeasures.h"
#include "../Growth/PlantLightEstimate.h"
#include "PlantGraftAttaching.h"
#include "PlantGraftJoining.h"
#include "PlantSitePicking.h"
#include "PlantSitePose.h"

#include <PlantGraphTools/Distribution/PlantGraftPlacing.h>
#include <PlantGraphTools/Distribution/PlantSiteFinding.h>

namespace rocks::plant {

namespace {

// 붙일 식물이 나무와 똑같이 성장 자료가 있거나 없는지다.
bool IsGrownAlike(const PlantGraftStock& stock, const PlantSkeleton& host) noexcept {
    for (const PlantGraftStock::Plant& plant : stock.Plants()) {
        if (!plant.isMask && stock.SkeletonOf(plant).HasGrowth() != host.HasGrowth()) {
            return false;
        }
    }

    return true;
}

// 가지마다 시작하는 굵기다.
Result<void> MeasureBaseRadii(const PlantSkeleton& host, const PlantSkeletonTree& tree,
                              Array<float>& radii) noexcept {
    for (usize index = 0; index < host.branches.Size(); ++index) {
        const PlantBranch& branch = host.branches[index];
        const float radius = branch.IsTrunk()
                                 ? float{host.points[host.PointsOf(branch)[0]].radius}
                                 : BranchBaseRadius(host, tree, static_cast<uint32>(index));
        if (auto added = radii.TryPushBack(radius); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 자리마다 붙일 나무를 골라 grafts에 적는다. 가리개를 고른 자리는 뺀다.
Result<void> ChooseGrafts(const PlantDistributionSettings& settings, const PlantGraftStock& stock,
                          const PlantSkeleton& host, Span<const PlantSite> sites,
                          const PlantBodyWork& work, Array<PlantGraft>& grafts) noexcept {
    PlantSitePicker picker(settings.conditions, settings.randomSeed, work.allocator);
    for (const PlantGraftStock::Plant& plant : stock.Plants()) {
        if (auto added = picker.Add(stock.ConditionsOf(plant)); !added) {
            return added;
        }
    }

    Array<uint32> picked(work.allocator);
    const auto isSkipped = [](const PlantSite&) noexcept { return false; };
    if (auto chosen = PickForPlantSites(picker, host, sites, work, isSkipped, picked); !chosen) {
        return chosen;
    }

    for (usize at = 0; at < sites.Size(); ++at) {
        if (stock.Plants()[picked[at]].isMask) {
            continue;
        }

        const PlantSite& site = sites[at];
        if (auto added = grafts.TryPushBack({.plant = picked[at],
                                             .rotation = RotationOfPlantSite(site),
                                             .scale = site.scale,
                                             .branch = site.branch,
                                             .segment = site.segment,
                                             .fraction = site.fraction});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

bool HasPlantToGraft(Span<const PlantGraftSource> sources) noexcept {
    for (const PlantGraftSource& source : sources) {
        if (source.skeleton == nullptr) {
            continue;
        }

        for (const PlantBranch& branch : source.skeleton->branches) {
            if (branch.IsTrunk() && branch.pointCount >= 2) {
                return true;
            }
        }
    }

    return false;
}

Result<void> GraftPlants(const PlantGraftDistributorSettings& settings,
                         Span<const PlantGraftSource> sources, const PlantSkeleton& host,
                         const PlantSkeletonTree& tree, WorkerScheduler* scheduler,
                         PlantSkeleton& result, const CancelToken& cancel) noexcept {
    if (auto valid = PlantGraftDistributorSettings::Validate(settings); !valid) {
        return valid;
    }

    if (auto copied = result.CopyFrom(host); !copied) {
        return copied;
    }

    if (host.branches.IsEmpty() || !HasPlantToGraft(sources)) {
        return Result<void>::Success();
    }

    Allocator& allocator = result.points.GetAllocator();
    PlantGraftStock stock(allocator);
    if (auto built = stock.Build(sources); !built) {
        return built;
    }

    if (!IsGrownAlike(stock, host)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Array<float> radii(allocator);
    if (auto measured = MeasureBaseRadii(host, tree, radii); !measured) {
        return measured;
    }

    Array<PlantSite> sites(allocator);
    if (auto found = FindPlantSites(settings.distribution, {host, tree, radii.View()}, 0.0f,
                                    PlantSkeletonTree::MaxBranches, scheduler, sites, cancel);
        !found) {
        return found;
    }

    const PlantBodyWork work{allocator, scheduler, cancel};
    Array<PlantGraft> grafts(allocator);
    auto done = ChooseGrafts(settings.distribution, stock, host, sites.View(), work, grafts);
    if (!done || grafts.IsEmpty()) {
        return done;
    }

    done = AttachPlantGrafts(radii.View(), Span<PlantGraft>(grafts.Data(), grafts.Size()), result);
    if (done) {
        done = JoinPlantGrafts(stock, grafts.View(), tree, radii.View(), settings.radiusMatch,
                               result, cancel);
    }

    if (done && settings.isLightEstimated) {
        done = EstimatePlantLight(work, result);
    }

    return done;
}

} // namespace rocks::plant
