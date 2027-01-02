// 올해 자랄 눈을 고르고 끝과 가지를 낸다(Docs/Design/Foliage 16.5절의 차례 4–8 — UE FindSprouts,
// ApicalGrowthCycle, AxillaryGrowthCycle, CodominantGrowth).
#include "PlantGrowthState.h"
#include "PlantPhyllotaxy.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>

namespace rocks::plant {

namespace {

// 밑동을 누르는 값이 이보다 크면 곁눈이 나지 않는다.
constexpr float MostRadicalAuxin = 0.05f;
// 이만큼 쌓인 끝이 갈라질 수 있다.
constexpr float ReadyCytokinin = 0.99f;

// 눈 하나에서 무엇이 나는지다.
enum class Sprouting : uint8 {
    None,
    Tip,
    Split,
    Side
};

float Fraction(float length, float whole) noexcept {
    return whole > 0.0f ? math::Clamp(length / whole, 0.0f, 1.0f) : 0.0f;
}

float Opposite(float chance) noexcept {
    return 1.0f - chance;
}

// 정한 방향에서 가장 많이 angle만큼 벗어난 방향이다. x와 y는 0과 1 사이다(UE SampleDirectionCone).
Vec3 DirectionInCone(const Vec3& direction, float angle, float x, float y) noexcept {
    if (angle <= 0.0f) {
        return direction;
    }

    const float height = math::Lerp(1.0f, math::Cos(angle), x);
    const float across = math::Sqrt(math::Max(1.0f - height * height, 0.0f));
    const float around = y * 2.0f * math::Pi<float>;
    Vec3 first;
    Vec3 second;
    math::FindBestAxisVectors(direction, first, second);
    return (first * (across * math::Cos(around)) + second * (across * math::Sin(around)) +
            direction * height)
        .NormalizedOr(direction);
}

// 눈 하나를 키운다. 상태의 배열이 늘어나므로 눈을 복사해 둔다.
class BudSprouter {
public:
    BudSprouter(const PlantGrowthStep& step, uint32 index) noexcept
        : settings_(step.settings), random_(step.random), state_(step.state), index_(index),
          bud_(step.state.buds[index]), generation_(bud_.growth.development.generation),
          year_(step.state.PlantAge(bud_)), key_(bud_.growth.key),
          frame_{bud_.growth.directions.apical, bud_.growth.directions.axillary,
                 bud_.growth.directions.up} {
    }

    Result<void> Run() noexcept {
        switch (Choose()) {
        case Sprouting::None:
            break;
        case Sprouting::Tip:
            return GrowTip();
        case Sprouting::Split:
            return SplitTip();
        case Sprouting::Side:
            return GrowSides();
        }

        return Result<void>::Success();
    }

private:
    Sprouting Choose() const noexcept {
        const PlantBudStatus& status = bud_.growth.status;
        if (!status.isDormant || status.isTriggered || status.isInactive) {
            return Sprouting::None;
        }

        if (status.isApicalMeristem) {
            if (!IsTipGrowing()) {
                return Sprouting::None;
            }

            return IsSplitting() ? Sprouting::Split : Sprouting::Tip;
        }

        return status.isAxillary && IsSideGrowing() ? Sprouting::Side : Sprouting::None;
    }

    // 곡선의 가로축이다.
    float AlongCurve(PlantRampBasis basis) const noexcept {
        const PlantGrowthSettings& growth = settings_.growth;
        if (generation_ > 1 && basis == PlantRampBasis::Branch) {
            return Fraction(bud_.LengthFromTrunk(), growth.branchLength);
        }

        const float height = bud_.point.position.z - state_.GroundHeight(bud_);
        return math::Lerp(Fraction(bud_.point.lengthFromRoot, growth.plantLength),
                          Fraction(height, growth.plantLength), growth.corymb);
    }

    bool IsTipGrowing() const noexcept {
        const PlantGrowthSettings& growth = settings_.growth;
        const bool isBranch = generation_ > 1;
        const bool isOwn = isBranch && growth.useApicalBranchGradient;
        const TangentCurve& curve = isOwn ? growth.apicalBranchGradient : growth.apicalGradient;
        const float chance =
            curve.Evaluate(AlongCurve(isOwn ? growth.apicalBranchBasis : growth.apicalBasis));
        const float scale = isBranch ? growth.apicalBranchGrowth : growth.apicalTrunkGrowth;
        return random_.Value(key_, PlantRandomUse::TipChoice, year_) * scale > Opposite(chance);
    }

    bool IsSplitting() const noexcept {
        const PlantBifurcationSettings& split = settings_.BifurcationOf(generation_);
        return split.isEnabled && bud_.growth.hormones.cytokinin > ReadyCytokinin &&
               random_.Value(key_, PlantRandomUse::SplitChoice) > Opposite(split.splitChance);
    }

    // 0이면 모두 난다. 곧은 아래의 높이는 반올림 때문에 -1보다 조금 작을 수 있어 견주지 않는다.
    bool IsTooLow(const Vec3& direction) const noexcept {
        const float least = settings_.gravity.minUpwardness;
        return least > 0.0f && direction.z < (least - 0.5f) * 2.0f;
    }

    bool IsSideGrowing() const noexcept {
        const PlantGrowthSettings& growth = settings_.growth;
        const PlantBudHormones& hormones = bud_.growth.hormones;
        if (generation_ >= growth.maxGeneration ||
            hormones.apical > Opposite(settings_.AuxinOf(generation_).apicalDominance) ||
            hormones.radical > MostRadicalAuxin ||
            bud_.growth.light.available < settings_.PhototropismOf(generation_).lightRequirement ||
            IsTooLow(frame_.axillary)) {
            return false;
        }

        const bool isBranch = generation_ > 1;
        const bool isOwn = isBranch && growth.useAxillaryBranchGradient;
        const TangentCurve& curve = isOwn ? growth.axillaryBranchGradient : growth.axillaryGradient;
        const float chance =
            curve.Evaluate(AlongCurve(isOwn ? growth.axillaryBranchBasis : growth.axillaryBasis));
        const float scale = isBranch ? growth.axillaryBranchGrowth : growth.axillaryTrunkGrowth;
        const uint32 year = growth.isAxillaryRetried ? year_ : 0;
        return random_.Value(key_, PlantRandomUse::SideChoice, year) * scale > Opposite(chance);
    }

    // index번째 싹의 길이(cm)다(UE SetAxialElongation). isTip은 끝이 자라거나 갈라지는 것이다.
    float LengthOf(bool isTip, uint32 index) const noexcept {
        const PlantGrowthSettings& growth = settings_.growth;
        const float scale = isTip && generation_ <= 1 ? 1.0f : growth.branchScale;
        const float plain = growth.segmentLength * scale;
        const float light = bud_.growth.light.available;
        const float lit =
            growth.lengthLightImpact > 0.0f ? plain + plain * (1.0f - light) : plain * light;
        const float adjusted = math::Lerp(plain, lit, math::Abs(growth.lengthLightImpact));
        const float change = random_.Value(key_, PlantRandomUse::Length, 0, index) * 2.0f - 1.0f;
        const float varied = adjusted * (1.0f + change * growth.lengthRandomness);
        return math::Max(math::Lerp(varied, growth.segmentLength, growth.lengthBias), 0.0f) *
               math::Lerp(1.0f, bud_.growth.seedRadiusRatio, growth.seedRadiusEffect);
    }

    Vec3 RandomDirection(const Vec3& direction, float degrees, PlantRandomUse use,
                         uint32 index) const noexcept {
        return DirectionInCone(direction, math::DegreesToRadians(degrees),
                               random_.Value(key_, use, 0, index * 2),
                               random_.Value(key_, use, 0, index * 2 + 1));
    }

    // 밝은 두 방향을 bias로 섞은 것이다. 둘이 벌어질수록 짧다.
    Vec3 LightDirection(float bias) const noexcept {
        const PlantBudDirections& ways = bud_.growth.directions;
        return Lerp(ways.lightOptimal, ways.lightSuboptimal, bias);
    }

    static Vec3 Toward(const Vec3& direction, const Vec3& light, float amount) noexcept {
        return Lerp(direction, light, amount).NormalizedOr(direction);
    }

    // 끝이 나아가는 쪽이다. 씨앗은 처음 방향대로 난다.
    Vec3 TipDirection(const Vec3& direction) const noexcept {
        const PlantPhototropismSettings& light = settings_.PhototropismOf(generation_);
        const float amount = bud_.growth.status.isSeed ? 0.0f : light.apical;
        const Vec3 turned =
            RandomDirection(direction, settings_.DirectionalOf(generation_).apicalRandomAngle,
                            PlantRandomUse::TipAngle, 0);
        return Toward(turned, LightDirection(light.apicalBias), amount);
    }

    // 어긋내기로 도는 만큼이다. share는 그 가운데 이 싹의 몫이다.
    float StaggerAngle(float share) const noexcept {
        const PlantPhyllotaxySettings& place = settings_.PhyllotaxyOf(generation_);
        return bud_.growth.status.isSeed
                   ? 0.0f
                   : math::DegreesToRadians((90.0f - place.axilAngle) * place.stagger * share);
    }

    // 이 눈에서 난 눈이다. 자라는 쪽은 frame이다.
    GrowingBud MakeBud(const PlantBudFrame& frame, float length, PlantRandomUse keyUse,
                       uint32 keyIndex) const noexcept {
        GrowingBud made;
        made.point.position = bud_.point.position + frame.apical * length;
        made.point.lengthFromRoot = bud_.point.lengthFromRoot + length;
        made.point.lengthFromSeed = bud_.point.lengthFromSeed + length;
        made.previous = index_;
        made.branch = bud_.branch;
        made.isNew = true;

        PlantBudGrowth& growth = made.growth;
        growth.key = PlantLineageKey(key_, keyUse, keyIndex);
        growth.directions.apical = frame.apical;
        growth.directions.axillary = frame.axillary;
        growth.directions.up = frame.up;
        growth.directions.lightOptimal = frame.apical;
        growth.directions.lightSuboptimal = frame.apical;
        growth.directions.guide = frame.apical;
        growth.hormones.apical = 1.0f;
        growth.hormones.axillary = 1.0f;
        growth.light = bud_.growth.light;
        growth.development.generation = generation_;
        growth.meristem.multiplier = bud_.growth.meristem.multiplier;
        growth.status.isApicalMeristem = true;
        growth.status.isDormant = true;
        growth.seedRadius = bud_.growth.seedRadius;
        growth.seedRadiusRatio = bud_.growth.seedRadiusRatio;
        return made;
    }

    // count개로 나뉠 때 하나의 굵기 배율이다.
    float SharedMultiplier(int32 count) const noexcept {
        const float own = bud_.growth.meristem.multiplier;
        return math::Lerp(own, own / static_cast<float>(count), settings_.growth.whorlRadiusImpact);
    }

    void MarkTriggered(int32 count) noexcept {
        PlantBudStatus& status = state_.buds[index_].growth.status;
        status.numTriggered = count;
        status.isTriggered = true;
        status.isDormant = false;
    }

    Result<void> GrowTip() noexcept {
        const PlantPhyllotaxySettings& place = settings_.PhyllotaxyOf(generation_);
        const PlantBifurcationSettings& split = settings_.BifurcationOf(generation_);
        PlantBudFrame frame = frame_;
        frame.axillary =
            TurnAbout(frame.apical, PhyllotaxyTurn(place)).RotateVector(frame.axillary);
        // 어긋내기, 무작위, 빛을 따라 끝이 도는 만큼 세 방향이 함께 돈다.
        const Vec3 staggered = TurnAbout(Cross(frame.apical, frame.axillary), StaggerAngle(1.0f))
                                   .RotateVector(frame.apical);
        frame = frame.Turned(TurnBetween(frame.apical, TipDirection(staggered)));

        GrowingBud made = MakeBud(frame, LengthOf(true, 0), PlantRandomUse::TipKey, 0);
        const PlantBudHormones& hormones = bud_.growth.hormones;
        made.growth.hormones.axillaryInhibition = hormones.axillaryInhibition;
        made.growth.hormones.radical = hormones.radical * 0.5f;
        const float picked = random_.Value(key_, PlantRandomUse::Cytokinin);
        const float built =
            split.cytokininBuildup * math::Lerp(1.0f, picked, split.cytokininRandomness);
        made.growth.hormones.cytokinin = math::Clamp(hormones.cytokinin + built, 0.0f, 1.0f);
        made.growth.development.branchAge = bud_.growth.development.branchAge;

        PlantBudStatus& status = state_.buds[index_].growth.status;
        status.isApicalMeristem = false;
        status.isAxillary = true;
        return state_.AddBud(made);
    }

    // 곁눈에서 나는 index번째 가지의 방향이다.
    PlantBudFrame SideFrame(const PlantPhyllotaxySettings& place, int32 index,
                            int32 count) const noexcept {
        const bool isFromTrunk = generation_ <= 1;
        const bool isReset =
            isFromTrunk && !settings_.isBranchPhyllotaxySame && settings_.branchPhyllotaxy.isReset;
        const Vec3 across = Cross(frame_.apical, frame_.axillary);
        const Quat outward = TurnBetween(frame_.apical, frame_.axillary);
        // 먼저 줄기와 직각으로 난 가지다. 그 가지의 첫 곁눈은 줄기의 잎차례를 잇는다.
        PlantBudFrame frame{frame_.axillary, across, frame_.apical};
        if (!isReset) {
            frame.axillary = outward.RotateVector(
                TurnAbout(frame_.apical, PhyllotaxyTurn(place)).RotateVector(frame_.axillary));
        }

        if (isFromTrunk) {
            const Quat offset = TurnAbout(frame_.axillary,
                                          math::DegreesToRadians(settings_.PhyllotaxyOf(2).offset));
            frame.axillary = offset.RotateVector(frame.axillary);
            frame.up = offset.RotateVector(frame.up);
        } else {
            frame.up = outward.RotateVector(frame_.up);
        }

        frame = frame.Turned(TurnAbout(across, -math::DegreesToRadians(place.axilAngle)));
        const Quat around =
            TurnAbout(frame_.apical, 2.0f * math::Pi<float> * static_cast<float>(index) /
                                         static_cast<float>(count));
        frame = frame.Turned(around);
        frame = frame.Turned(TurnAbout(Cross(frame_.apical, frame.apical), StaggerAngle(0.5f)));
        return frame.Turned(
            FlattenTurn(place, frame_.apical, frame_.up, around.RotateVector(frame_.axillary)));
    }

    Result<void> GrowSides() noexcept {
        const PlantPhyllotaxySettings& place = settings_.PhyllotaxyOf(generation_);
        const PlantPhototropismSettings& light = settings_.PhototropismOf(generation_);
        const int32 count = PhyllotaxyCount(place, random_, key_, PlantRandomUse::SideCount);
        MarkTriggered(count);
        for (int32 index = 0; index < count; ++index) {
            const auto at = static_cast<uint32>(index);
            const PlantBudFrame straight = SideFrame(place, index, count);
            const Vec3 turned = RandomDirection(
                straight.apical, settings_.DirectionalOf(generation_).axillaryRandomAngle,
                PlantRandomUse::SideAngle, at);
            // 끝과 달리 곁가지는 섞은 방향의 길이를 1로 맞춘다(UE와 같다).
            const Vec3 apical = Toward(
                turned, LightDirection(light.axillaryBias).NormalizedOr(Vec3()), light.axillary);
            const PlantBudFrame frame = straight.Turned(TurnBetween(straight.apical, apical));
            GrowingBud made = MakeBud(frame, LengthOf(false, at), PlantRandomUse::SideKey, at);
            made.growth.hormones.axillaryInhibition = bud_.growth.hormones.ethylene;
            made.growth.hormones.radical = settings_.AuxinOf(generation_ + 1).radicalAuxin;
            made.growth.development.generation = generation_ + 1;
            made.growth.meristem.multiplier = SharedMultiplier(count);
            made.growth.meristem.parentDot = Dot(frame.apical, frame_.apical);
            if (auto added = AddToNewBranch(made); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Result<void> SplitTip() noexcept {
        const PlantBifurcationSettings& split = settings_.BifurcationOf(generation_);
        const int32 count =
            random_.Count(key_, PlantRandomUse::SplitCount, split.minSplits, split.maxSplits);
        MarkTriggered(count);
        PlantBudStatus& status = state_.buds[index_].growth.status;
        status.isApicalMeristem = false;
        status.isCodominant = true;

        const Vec3 middle = TipDirection(frame_.apical);
        const Vec3 across = Cross(middle, frame_.axillary);
        const Vec3 outward = TurnAbout(across, -math::DegreesToRadians(split.splitAngle))
                                 .RotateVector(frame_.axillary);
        const PlantBudFrame first = frame_.Turned(TurnBetween(frame_.apical, outward));
        const Quat lean = TurnAbout(
            across, -math::DegreesToRadians((90.0f - split.splitAngle) * split.splitBias));
        for (int32 index = 0; index < count; ++index) {
            const auto at = static_cast<uint32>(index);
            const Quat around =
                TurnAbout(middle, 2.0f * math::Pi<float> * static_cast<float>(index) /
                                      static_cast<float>(count));
            const PlantBudFrame straight = first.Turned(around).Turned(lean);
            const Vec3 turned = RandomDirection(
                straight.apical, settings_.DirectionalOf(generation_).splitRandomAngle,
                PlantRandomUse::SplitAngle, at);
            const PlantBudFrame frame = straight.Turned(TurnBetween(straight.apical, turned));
            GrowingBud made = MakeBud(frame, LengthOf(true, at), PlantRandomUse::SplitKey, at);
            made.growth.hormones.axillaryInhibition = bud_.growth.hormones.axillaryInhibition;
            made.growth.hormones.radical = bud_.growth.hormones.radical * 0.5f;
            made.growth.development.branchAge = bud_.growth.development.branchAge;
            made.growth.meristem.multiplier = SharedMultiplier(count);
            made.growth.meristem.parentDot = Dot(frame.apical, frame_.apical);
            // 첫 싹은 같은 가지를 잇는다.
            auto added = index == 0 ? state_.AddBud(made) : AddToNewBranch(made);
            if (!added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddToNewBranch(GrowingBud& made) noexcept {
        auto branch = state_.AddBranch(index_, made.growth.key);
        if (!branch) {
            return Result<void>::Failure(branch.Error());
        }

        made.branch = branch.Value();
        return state_.AddBud(made);
    }

    const PlantGrowerSettings& settings_;
    const PlantRandom& random_;
    PlantGrowthState& state_;
    uint32 index_;
    GrowingBud bud_;
    int32 generation_;
    uint32 year_;
    uint64 key_;
    PlantBudFrame frame_;
};

} // namespace

Result<void> SproutPlantBuds(const PlantGrowthStep& step) noexcept {
    // 올해 난 눈은 올해 자라지 않는다.
    const auto count = static_cast<uint32>(step.state.buds.Size());
    for (uint32 index = 0; index < count; ++index) {
        if (auto grown = BudSprouter(step, index).Run(); !grown) {
            return grown;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::plant
