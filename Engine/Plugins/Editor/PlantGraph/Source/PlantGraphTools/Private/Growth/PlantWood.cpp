// 나무가 굵어지고 제 무게로 휜다(Docs/Design/Foliage 16.5절의 차례 9와 10 — UE PostGrowth,
// ApplyDavinciWeight, ApplyGravityWeight).
#include "PlantGrowthState.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>

namespace rocks::plant {

namespace {

// 곁눈의 호르몬이 해마다 줄어드는 몫이다.
constexpr float HormoneLoss = 0.1f;
constexpr double CentimetersPerMeter = 100.0;
// 눈 하나의 잎이 보태는 짐의 배율이다.
constexpr float LeafLoad = 0.1f;
// 한 점에서 한 해에 휘는 가장 큰 각(라디안)이다.
constexpr double MostBend = 0.5;

void ThickenBud(const PlantGrowerSettings& settings, GrowingBud& bud) noexcept {
    PlantBudGrowth& growth = bud.growth;
    PlantBudHormones& hormones = growth.hormones;
    const float aging = settings.foliage.ethyleneBuildup;
    if (bud.isThickened) {
        bud.point.radius += YearlyThickening(settings.growth, growth);
        ++growth.development.relativeBudAge;
        hormones.apical *= 1.0f - settings.AuxinOf(growth.development.generation).falloff;
        hormones.axillary *= 1.0f - HormoneLoss;
        hormones.axillaryInhibition *= 1.0f - HormoneLoss;
        hormones.ethylene += aging;
    } else if (bud.isNew) {
        ++growth.development.relativeBudAge;
    } else if (growth.status.isInactive) {
        hormones.ethylene += aging * 0.5f;
    }

    hormones.ethylene = math::Clamp(hormones.ethylene, 0.0f, 1.0f);
}

// 눈 하나의 짐이다. 나무의 무게는 굵기(m) × 길이(m)다.
struct BudLoad {
    double wood = 0.0;
    float leaves = 0.0f;
};

// 한 점에서 그 끝 쪽 마디가 휘는 값들이다.
struct BendLoad {
    double wood = 0.0;
    float leaves = 0.0f;
    float radius = 0.0f;
    int32 age = 0;
    float free = 1.0f;
};

class PlantBender {
public:
    explicit PlantBender(const PlantGrowthStep& step) noexcept
        : settings_(step.settings), gravity_(step.settings.gravity), state_(step.state),
          loads_(step.state.buds.GetAllocator()), grounded_(step.state.buds.GetAllocator()),
          turns_(step.state.buds.GetAllocator()), places_(step.state.buds.GetAllocator()) {
    }

    Result<void> Run() noexcept {
        auto sized = loads_.TryResize(state_.buds.Size());
        if (sized) {
            sized = grounded_.TryResize(state_.branches.Size());
        }

        if (sized) {
            sized = turns_.TryResize(state_.buds.Size());
        }

        if (sized) {
            sized = places_.TryResize(state_.buds.Size());
        }

        if (!sized) {
            return sized;
        }

        if (gravity_.groundContact == PlantGroundContact::Lie) {
            LieDown();
        }

        Weigh();
        Bend();
        Realign();
        return Result<void>::Success();
    }

private:
    // 땅 밑으로 내려간 마디를 눕힌다. 길이는 그대로고 끝 쪽이 함께 옮겨 간다.
    void LieDown() noexcept {
        for (usize index = 0; index < state_.buds.Size(); ++index) {
            GrowingBud& bud = state_.buds[index];
            const Vec3 position = bud.point.position;
            places_[index] = position;
            if (bud.previous == NoPlantIndex) {
                continue;
            }

            // 뿌리 쪽은 이미 옮겼으므로 처음 마디를 다시 붙인다.
            const Vec3& start = state_.buds[bud.previous].point.position;
            const Vec3 segment = position - places_[bud.previous];
            bud.point.position = start + segment;
            if (bud.point.position.z < state_.GroundHeight(bud)) {
                const Vec3 flat = Vec3(segment.x, segment.y, 0.0f).NormalizedOr(FlatSide(bud));
                bud.point.position = start + flat * segment.Length();
            }
        }
    }

    // 곧게 내려가던 마디가 누울 쪽이다.
    static Vec3 FlatSide(const GrowingBud& bud) noexcept {
        const Vec3& side = bud.growth.directions.axillary;
        return Vec3(side.x, side.y, 0.0f).NormalizedOr(Vec3(1.0f, 0.0f, 0.0f));
    }

    // 끝에서 뿌리로 짐을 쌓는다. 가지의 짐은 붙은 점에 더한다.
    void Weigh() noexcept {
        for (usize index = 0; index < state_.buds.Size(); ++index) {
            const GrowingBud& bud = state_.buds[index];
            const bool hasLeaves =
                bud.growth.hormones.ethylene < settings_.foliage.ethyleneThreshold;
            loads_[index].wood =
                bud.point.radius / CentimetersPerMeter * (SegmentLength(bud) / CentimetersPerMeter);
            loads_[index].leaves = hasLeaves ? gravity_.foliageWeight * LeafLoad : 0.0f;
        }

        for (usize index = state_.branches.Size(); index-- > 0;) {
            const GrowingBranch& branch = state_.branches[index];
            BudLoad carried;
            uint32 passed = 0;
            for (uint32 at = branch.last;; at = state_.buds[at].previous) {
                Carry(at, carried, passed);
                grounded_[index] = grounded_[index] || IsOnGround(at);
                if (grounded_[index]) {
                    loads_[at] = BudLoad();
                }

                carried = loads_[at];
                ++passed;
                if (at == branch.first) {
                    break;
                }
            }

            if (!branch.IsTrunk()) {
                Carry(branch.attach, carried, passed);
            }
        }
    }

    void Carry(uint32 at, const BudLoad& carried, uint32 passed) noexcept {
        loads_[at].wood += carried.wood;
        loads_[at].leaves += carried.leaves / static_cast<float>(passed + 2);
    }

    // 땅에 놓인 눈에서 가지의 밑까지는 땅이 받친다.
    bool IsOnGround(uint32 at) const noexcept {
        const GrowingBud& bud = state_.buds[at];
        return gravity_.groundContact == PlantGroundContact::Lie && bud.previous != NoPlantIndex &&
               bud.point.position.z - state_.GroundHeight(bud) <
                   settings_.growth.segmentLength * 0.5f;
    }

    float SegmentLength(const GrowingBud& bud) const noexcept {
        return bud.previous == NoPlantIndex
                   ? 0.0f
                   : Distance(bud.point.position, state_.buds[bud.previous].point.position);
    }

    // 뿌리에서 끝으로 가며 위의 회전을 모두 받은 뒤 제 마디를 휜다.
    void Bend() noexcept {
        for (usize index = 0; index < state_.buds.Size(); ++index) {
            GrowingBud& bud = state_.buds[index];
            places_[index] = bud.point.position;
            turns_[index] = Quat::Identity();
            if (bud.previous == NoPlantIndex) {
                continue;
            }

            const Quat& before = turns_[bud.previous];
            const Vec3 straight = bud.point.position - places_[bud.previous];
            const Vec3 segment = before.RotateVector(straight);
            const Quat bend = BendOf(LoadOn(index), segment);
            // 마디가 많아도 회전의 길이가 1에서 벗어나지 않게 한다.
            auto turn = (bend * before).TryNormalize();
            turns_[index] = turn ? turn.Value() : before;
            bud.point.position =
                state_.buds[bud.previous].point.position + turns_[index].RotateVector(straight);
        }
    }

    // index의 눈으로 가는 마디를 그 뿌리 쪽 점에서 휘게 하는 짐이다. 가지의 첫 마디면 굵기와 잎의
    // 무게와 보강은 부모의 것이고 무게와 나이는 가지의 것이다.
    BendLoad LoadOn(usize index) const noexcept {
        const GrowingBud& bud = state_.buds[index];
        const GrowingBud& pivot = state_.buds[bud.previous];
        const bool isAttached = pivot.branch != bud.branch;
        BendLoad load;
        load.wood = isAttached ? loads_[index].wood : loads_[bud.previous].wood;
        load.leaves = loads_[bud.previous].leaves;
        load.radius = pivot.point.radius;
        load.age = (isAttached ? bud : pivot).growth.development.budAge;
        load.free = pivot.isThickened || pivot.isNew ? 1.0f - Reinforcement(pivot) : 0.0f;
        return load;
    }

    float Reinforcement(const GrowingBud& bud) const noexcept {
        const bool isTrunk =
            state_.BranchOf(bud).IsTrunk() || bud.growth.development.generation <= 1;
        return math::Max(isTrunk ? gravity_.trunkReinforcement : 0.0f,
                         bud.isInput ? gravity_.inputReinforcement : 0.0f);
    }

    // 16.5절의 식이다.
    Quat BendOf(const BendLoad& load, const Vec3& segment) const noexcept {
        const double length = static_cast<double>(segment.Length()) / CentimetersPerMeter;
        const double radius = load.radius / CentimetersPerMeter;
        if (length <= 0.0 || radius <= 0.0 || load.free <= 0.0f) {
            return Quat::Identity();
        }

        const double level = math::Sqrt(static_cast<double>(segment.x) * segment.x +
                                        static_cast<double>(segment.y) * segment.y);
        const double lean =
            math::Min(math::Atan2(level, math::Abs(static_cast<double>(segment.z))), 1.0);
        const double weight = load.wood * gravity_.cellWeight + load.leaves;
        const double pull = weight * gravity_.force * load.free * length * lean;
        const float stiffening =
            math::Clamp(static_cast<float>(load.age) / gravity_.stiffeningYears, 0.0f, 1.0f);
        const double stiffness =
            math::Lerp(gravity_.youngStiffness, gravity_.matureStiffness, stiffening);
        const double thickness = math::Pi<double> * 0.5 * radius;
        const double area = thickness * thickness;
        const double drop = pull * pull * pull / (3.0 * stiffness * area * area);
        const double fall = math::Atan2(level, -static_cast<double>(segment.z));
        const double angle =
            math::Min(math::Min(math::Asin(math::Min(drop / length, 1.0)), MostBend), fall);
        return TurnAbout(Cross(segment, Vec3(0.0f, 0.0f, -1.0f)), static_cast<float>(angle));
    }

    // 눈의 방향 셋을 새 마디에 맞춘다.
    void Realign() noexcept {
        for (GrowingBud& bud : state_.buds) {
            if (bud.previous == NoPlantIndex || bud.growth.status.isSeed) {
                continue;
            }

            PlantBudDirections& ways = bud.growth.directions;
            const Vec3 apical = (bud.point.position - state_.buds[bud.previous].point.position)
                                    .NormalizedOr(ways.apical);
            const Quat turn = TurnBetween(ways.apical, apical);
            ways.apical = apical;
            ways.axillary = turn.RotateVector(ways.axillary);
            ways.up = turn.RotateVector(ways.up);
        }
    }

    const PlantGrowerSettings& settings_;
    const PlantGrowthGravitySettings& gravity_;
    PlantGrowthState& state_;
    Array<BudLoad> loads_;
    Array<bool> grounded_;
    // 눈으로 오는 마디가 받은 회전이다.
    Array<Quat> turns_;
    // 옮기기 전의 자리다.
    Array<Vec3> places_;
};

} // namespace

void ThickenPlantWood(const PlantGrowthStep& step) noexcept {
    Array<GrowingBud>& buds = step.state.buds;
    for (usize index = buds.Size(); index-- > 0;) {
        GrowingBud& bud = buds[index];
        if (bud.previous != NoPlantIndex && (bud.isNew || bud.isThickened)) {
            buds[bud.previous].isThickened = true;
        }

        bud.growth.meristem.daVinci = 0.0f;
    }

    for (usize index = buds.Size(); index-- > 0;) {
        GrowingBud& bud = buds[index];
        ThickenBud(step.settings, bud);
        PlantBudMeristem& meristem = bud.growth.meristem;
        meristem.daVinci += YearlyThickening(step.settings.growth, bud.growth);
        if (bud.previous != NoPlantIndex) {
            buds[bud.previous].growth.meristem.daVinci += meristem.daVinci;
        }
    }
}

Result<void> BendPlantBranches(const PlantGrowthStep& step) noexcept {
    return PlantBender(step).Run();
}

} // namespace rocks::plant
