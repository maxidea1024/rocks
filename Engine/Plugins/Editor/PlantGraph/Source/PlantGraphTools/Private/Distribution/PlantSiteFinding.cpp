// 가지에서 놓을 자리 찾기(Docs/Design/Foliage 17.13절 — UE FPVParametricDistributionHelper,
// FPVHormoneDistributionHelper).
#include "../Body/PlantBodyWork.h"
#include "../Edits/PlantMeasures.h"
#include "../Growth/PlantPhyllotaxy.h"
#include "PlantSitePose.h"
#include "PlantSiteRanges.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <PlantGraphTools/Distribution/PlantSiteFinding.h>

namespace rocks::plant {

namespace {

constexpr usize BranchesPerChunk = 64;
// 가지의 끝에서 이 안(cm)이면 끝이다.
constexpr float TipReach = 0.1f;
// 이보다 가까운 두 자리(cm)는 하나로 본다.
constexpr float SamePlace = 0.001f;
// 이보다 작은 것은 놓지 않는다.
constexpr float SmallestScale = 1.0e-4f;
// 곡선이 간격을 넓히는 가장 큰 배수다.
constexpr float WidestSpacing = 10.0f;
// 마디에서 이만큼도 벌어지지 않은 것은 바깥이 어느 쪽인지 알 수 없다.
constexpr float LeastOutward = 0.001f;

float EvaluateSiteCurve(const TangentCurve& curve, float at, float minimum,
                        float maximum) noexcept {
    const float value = curve.Evaluate(at);
    return math::IsFinite(value) ? math::Clamp(value, minimum, maximum) : minimum;
}

// 성장의 잎차례 함수에 줄 설정이다.
PlantPhyllotaxySettings TurnSettings(const PlantArrangementSettings& from) noexcept {
    PlantPhyllotaxySettings to;
    to.type = from.type;
    to.form = from.form;
    to.additionalAngle = from.additionalAngle;
    return to;
}

struct FindingContext {
    const PlantDistributionSettings& settings;
    const PlantSiteSource& source;
    const PlantBranchLengths& lengths;
    const PlantSiteRanges& ranges;
    const PlantRandom random;
    const float turn;
    const float trunkOffset;
    const usize maxSites;
};

// 가지 하나의 자리를 찾는다.
class BranchSites {
public:
    BranchSites(const FindingContext& context, uint32 branch, Array<PlantSite>& sites) noexcept
        : context_(context), settings_(context.settings),
          isHormone_(context.settings.mode == PlantDistributionMode::Hormone),
          arrangement_(isHormone_ ? settings_.hormone.arrangement
                                  : settings_.parametric.arrangement),
          branch_(branch), length_(context.lengths.lengths[branch]),
          reader_(context.source, context.lengths, branch), sites_(sites) {
        const PlantBranch& self = context.source.skeleton.branches[branch];
        key_ = self.key != 0 ? self.key : self.number;
    }

    Result<void> Find() noexcept {
        return isHormone_ ? FindByHormone() : FindByCurve();
    }

private:
    Result<void> FindByCurve() noexcept {
        const PlantParametricSettings& settings = settings_.parametric;
        const PlantBranch& branch = context_.source.skeleton.branches[branch_];
        const uint32 generation = TipGeneration(context_.source.skeleton, branch);
        if (settings.density == 0 || generation < static_cast<uint32>(settings.firstGeneration) ||
            generation > static_cast<uint32>(settings.lastGeneration)) {
            return Result<void>::Success();
        }

        const bool isOnPlant = settings.spacingBasis == PlantDistributionBasis::Plant;
        const float longest = context_.lengths.longest;
        const float measured =
            isOnPlant ? math::Lerp(context_.lengths.average, longest, 0.33f) : length_;
        const int32 count = math::Max(
            static_cast<int32>(static_cast<float>(settings.density) * (measured / longest)), 1);
        StartAround(reader_.PointAt(0).frame);
        const float base = context_.lengths.bases[branch_];
        float previous = -1.0f;
        bool hasTip = false;
        for (int32 index = 0; index < count; ++index) {
            float along = settings.range.max;
            if (count > 1) {
                const float at = static_cast<float>(index) / static_cast<float>(count - 1);
                along = settings.range.Interpolate(
                    EvaluateSiteCurve(settings.spacingCurve, at, 0.0f, 1.0f));
            }

            if (isOnPlant) {
                if (along < base) {
                    continue;
                }

                const float rest = 1.0f - base;
                along = rest > 1.0e-6f ? math::Min((along - base) / rest, 1.0f) : 1.0f;
            }

            float distance = along * length_;
            if (previous >= 0.0f && math::Abs(distance - previous) < SamePlace) {
                continue;
            }

            previous = distance;
            if (distance < SamePlace) {
                ++places_;
                continue;
            }

            const bool isTip = length_ - distance < TipReach;
            if (isTip && hasTip) {
                continue;
            }

            hasTip = hasTip || isTip;
            distance = isTip ? length_ : distance;
            if (auto placed = PlaceAround(reader_.SpotAt(distance), distance / length_, isTip);
                !placed) {
                return placed;
            }
        }

        return Result<void>::Success();
    }

    Result<void> FindByHormone() noexcept {
        const PlantHormoneSettings& settings = settings_.hormone;
        const usize most = settings.maxPerBranch < 0 ? context_.maxSites
                                                     : static_cast<usize>(settings.maxPerBranch);
        // 아주 긴 가지에서도 걸음이 사라지지 않게 double로 간다.
        double distance = length_;
        for (usize place = 0; distance >= static_cast<double>(SamePlace); ++place) {
            if (place >= most) {
                // 끝이 없는 것은 전체의 상한으로 막는다.
                return settings.maxPerBranch < 0
                           ? Result<void>::Failure(ErrorCode::CapacityExceeded)
                           : Result<void>::Success();
            }

            const float at = static_cast<float>(distance);
            const float along = math::Min(at / length_, 1.0f);
            const PlantBranchSpot spot = reader_.SpotAt(at);
            if (spot.ethylene <= settings.ethyleneThreshold + EthyleneSlack) {
                if (!hasStarted_) {
                    StartAround(spot.frame);
                }

                if (auto placed = PlaceAround(spot, along, place == 0); !placed) {
                    return placed;
                }
            }

            const float widened = EvaluateSiteCurve(settings.spacingCurve, along, 0.0f, 1.0f) *
                                  settings.spacingCurveEffect;
            distance -= static_cast<double>(settings.spacing) *
                        (1.0 + static_cast<double>(WidestSpacing * widened));
        }

        return Result<void>::Success();
    }

    // 둘레의 첫 방향을 정한다.
    void StartAround(const PlantBudFrame& frame) noexcept {
        hasStarted_ = true;
        apical_ = frame.apical;
        const Vec3 side = arrangement_.isReset
                              ? Cross(frame.apical, frame.up).NormalizedOr(frame.axillary)
                              : frame.axillary;
        side_ = TurnAbout(apical_, math::DegreesToRadians(arrangement_.offset))
                    .RotateVector(PerpendicularTo(apical_, side));
    }

    int32 CountAround(bool isTip) const noexcept {
        if (isTip && arrangement_.isTipSingle) {
            return 1;
        }

        switch (arrangement_.type) {
        case PlantPhyllotaxyType::Alternate:
        case PlantPhyllotaxyType::Spiral:
            return 1;
        case PlantPhyllotaxyType::Opposite:
        case PlantPhyllotaxyType::Decussate:
            return 2;
        case PlantPhyllotaxyType::Whorled:
            break;
        }

        // 고르게 뽑는다.
        const int32 span = math::Max(arrangement_.maxBuds - arrangement_.minBuds, 0) + 1;
        const float picked = context_.random.Value(key_, PlantRandomUse::SiteCount, 0, places_) *
                             static_cast<float>(span);
        return arrangement_.minBuds + math::Min(static_cast<int32>(picked), span - 1);
    }

    // 한 자리에 둘러 놓는다.
    Result<void> PlaceAround(const PlantBranchSpot& spot, float along, bool isTip) noexcept {
        const Vec3& apical = spot.frame.apical;
        side_ = PerpendicularTo(apical, TurnBetween(apical_, apical).RotateVector(side_));
        apical_ = apical;
        const Vec3 first =
            TurnAbout(apical, context_.turn * static_cast<float>(places_)).RotateVector(side_);
        const int32 count = CountAround(isTip);
        ++places_;
        const float plant = context_.lengths.PlantGradient(branch_, along);
        const PlantSiteGradients gradients = context_.ranges.Gradients(branch_, plant, along);
        for (int32 index = 0; index < count; ++index) {
            const float turn =
                2.0f * math::Pi<float> * static_cast<float>(index) / static_cast<float>(count);
            if (auto placed =
                    PlaceOne(spot, gradients, isTip, TurnAbout(apical, turn).RotateVector(first));
                !placed) {
                return placed;
            }
        }

        return Result<void>::Success();
    }

    Result<void> PlaceOne(const PlantBranchSpot& spot, const PlantSiteGradients& gradients,
                          bool isTip, const Vec3& side) noexcept {
        const uint32 index = sitesTried_++;
        const float scale =
            isHormone_ ? HormoneScale(spot, gradients, index) : CurveScale(gradients, index);
        if (!(scale > SmallestScale)) {
            return Result<void>::Success();
        }

        if (sites_.Size() >= context_.maxSites) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        PlantSitePose pose = isHormone_ ? HormonePose(spot, gradients, side)
                                        : CurvePose(spot, gradients, side, index);
        OrientPlantSite(settings_.orientation, spot, gradients, isTip, {key_, index}, pose);
        PlantSite site;
        site.position = spot.position;
        if (!isTip && context_.trunkOffset > 0.0f) {
            const Vec3 segment = reader_.DirectionOf(spot.segment);
            const Vec3 outward = pose.aim - segment * Dot(segment, pose.aim);
            if (outward.Length() > LeastOutward) {
                site.position = site.position + outward.NormalizedOr(outward) *
                                                    (spot.radius * context_.trunkOffset);
            }
        }

        site.aim = pose.aim;
        site.face = pose.face;
        site.scale = scale;
        site.branch = branch_;
        site.segment = spot.segment;
        site.fraction = spot.fraction;
        site.lengthFromRoot = spot.lengthFromRoot;
        site.index = index;
        site.conditions = context_.ranges.Conditions(spot, isTip);
        if (!site.position.IsFinite() || !math::IsFinite(site.scale)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return sites_.TryPushBack(site);
    }

    float HormoneScale(const PlantBranchSpot& spot, const PlantSiteGradients& gradients,
                       uint32 index) const noexcept {
        const PlantHormoneSettings& settings = settings_.hormone;
        const float shaped = settings.scaleCurve.Evaluate(1.0f - gradients.branch);
        const float thinned = shaped * (spot.radius + 0.1f);
        const float amount =
            math::Clamp(math::Lerp(shaped, thinned, settings.branchScaleImpact), 0.0f, 1.0f);
        return settings.scaleLimits.Interpolate(amount) * settings.scale *
               Drawn(PlantRandomUse::SiteScale, settings.scaleRandom, index);
    }

    float CurveScale(const PlantSiteGradients& gradients, uint32 index) const noexcept {
        const PlantParametricSettings& settings = settings_.parametric;
        const bool isOnBranch = settings.scaleBasis == PlantDistributionBasis::Branch;
        const float shaped = settings.scaleCurve.Evaluate(isOnBranch ? gradients.branchNormalized
                                                                     : gradients.plantNormalized);
        const float shortened = isOnBranch ? math::Lerp(1.0f, length_ / context_.lengths.longest,
                                                        settings.branchScaleImpact)
                                           : 1.0f;
        return shaped * shortened * settings.scale *
               Drawn(PlantRandomUse::SiteScale, settings.scaleRandom, index);
    }

    // 0도가 가지를 따라 눕고 90도가 곧게 선다.
    PlantSitePose HormonePose(const PlantBranchSpot& spot, const PlantSiteGradients& gradients,
                              const Vec3& side) const noexcept {
        const PlantHormoneSettings& settings = settings_.hormone;
        PlantSitePose pose{side, spot.lightOptimal.NormalizedOr(spot.frame.apical)};
        if (settings.isAxilAngleSet) {
            const float curved =
                EvaluateSiteCurve(settings.axilAngleCurve, 1.0f - gradients.branch, 0.0f, 1.0f) *
                settings.axilAngleCurveMax;
            const float angle =
                math::Lerp(settings.axilAngle, curved, settings.axilAngleCurveEffect);
            const Vec3& apical = spot.frame.apical;
            pose.aim =
                TurnAbout(Cross(apical, side), math::DegreesToRadians(angle)).RotateVector(apical);
        }

        return pose;
    }

    // 0도가 곧게 서고 90도가 가지를 따라 눕는다.
    PlantSitePose CurvePose(const PlantBranchSpot& spot, const PlantSiteGradients& gradients,
                            const Vec3& side, uint32 index) const noexcept {
        const PlantParametricSettings& settings = settings_.parametric;
        const float at = settings.axilAngleBasis == PlantDistributionBasis::Branch
                             ? gradients.branchNormalized
                             : gradients.plantNormalized;
        const float curved = EvaluateSiteCurve(settings.axilAngleCurve, at, -1.0f, 1.0f);
        const float angle =
            math::Clamp(settings.axilAngle * curved +
                            Drawn(PlantRandomUse::SiteAngle, settings.axilAngleRandom, index),
                        -90.0f, 90.0f);
        const Vec3& apical = spot.frame.apical;
        const Quat turn = TurnAbout(Cross(side, apical), math::DegreesToRadians(angle));
        return {turn.RotateVector(side), turn.RotateVector(apical)};
    }

    float Drawn(PlantRandomUse use, Interval<float> range, uint32 index) const noexcept {
        return range.Interpolate(context_.random.Value(key_, use, 0, index));
    }

    const FindingContext& context_;
    const PlantDistributionSettings& settings_;
    const bool isHormone_;
    const PlantArrangementSettings& arrangement_;
    const uint32 branch_;
    const float length_;
    const PlantBranchReader reader_;
    Array<PlantSite>& sites_;
    uint64 key_ = 0;
    Vec3 apical_;
    Vec3 side_;
    bool hasStarted_ = false;
    // 돌려나기의 차례와, 크기가 0인 것까지 센 수다.
    uint32 places_ = 0;
    uint32 sitesTried_ = 0;
};

bool NeedsGrowthForSites(const PlantDistributionSettings& settings) noexcept {
    return settings.mode == PlantDistributionMode::Hormone || settings.conditions.light.isActive ||
           settings.conditions.health.isActive || UsesPlantLight(settings.orientation);
}

// 가지를 몫으로 나눠 찾고 차례대로 잇는다.
Result<void> FindInChunks(const FindingContext& context, const PlantBodyWork& work,
                          Array<PlantSite>& sites) noexcept {
    const usize branches = context.source.skeleton.branches.Size();
    const usize chunkCount = (branches + BranchesPerChunk - 1) / BranchesPerChunk;
    Array<Array<PlantSite>> chunks(work.allocator);
    for (usize at = 0; at < chunkCount; ++at) {
        if (auto added = chunks.TryPushBack(Array<PlantSite>(work.allocator)); !added) {
            return added;
        }
    }

    // 몫마다 상한까지 차면 메모리가 너무 커지므로 모두의 수를 함께 센다.
    uint64 total = 0;
    auto found = work.ForEach(chunkCount, 1, [&](usize begin, usize end) noexcept -> ErrorCode {
        for (usize chunk = begin; chunk < end; ++chunk) {
            Array<PlantSite>& out = chunks[chunk];
            const usize last = math::Min((chunk + 1) * BranchesPerChunk, branches);
            for (usize branch = chunk * BranchesPerChunk; branch < last; ++branch) {
                if (!(context.lengths.lengths[branch] > 0.0f)) {
                    continue;
                }

                const usize before = out.Size();
                if (auto done = BranchSites(context, static_cast<uint32>(branch), out).Find();
                    !done) {
                    return done.Error();
                }

                const uint64 added = out.Size() - before;
                if (platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&total, added) +
                        added >
                    context.maxSites) {
                    return ErrorCode::CapacityExceeded;
                }
            }
        }

        return ErrorCode::None;
    });
    if (!found) {
        return found;
    }

    if (auto reserved = sites.TryReserve(static_cast<usize>(total)); !reserved) {
        return reserved;
    }

    for (const Array<PlantSite>& chunk : chunks) {
        if (auto added = sites.TryAppend(chunk.View()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> FindPlantSites(const PlantDistributionSettings& settings,
                            const PlantSiteSource& source, float trunkOffset, usize maxSites,
                            WorkerScheduler* scheduler, Array<PlantSite>& sites,
                            const CancelToken& cancel) noexcept {
    sites.Clear();
    if (source.skeleton.branches.IsEmpty()) {
        return Result<void>::Success();
    }

    if (!source.skeleton.HasGrowth() && NeedsGrowthForSites(settings)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Allocator& allocator = sites.GetAllocator();
    PlantBranchLengths lengths(allocator);
    if (auto measured = lengths.Measure(source); !measured) {
        return measured;
    }

    PlantSiteRanges ranges(settings, allocator);
    if (auto measured = ranges.Measure(source, lengths, cancel); !measured) {
        return measured;
    }

    const PlantArrangementSettings& arrangement = settings.mode == PlantDistributionMode::Hormone
                                                      ? settings.hormone.arrangement
                                                      : settings.parametric.arrangement;
    const FindingContext context{settings,
                                 source,
                                 lengths,
                                 ranges,
                                 PlantRandom(settings.randomSeed),
                                 PhyllotaxyTurn(TurnSettings(arrangement)),
                                 trunkOffset,
                                 maxSites};
    auto found = FindInChunks(context, {allocator, scheduler, cancel}, sites);
    if (!found) {
        sites.Clear();
    }

    return found;
}

} // namespace rocks::plant
