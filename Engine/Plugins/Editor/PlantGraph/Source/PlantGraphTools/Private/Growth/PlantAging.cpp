// 늙거나 그늘진 가지가 멈추고 삭고 떨어진다(Docs/Design/Foliage 16.5절의 차례 3 — UE
// AbscissionSenescence).
#include "PlantGrowthState.h"

#include <Core/Math/MathUtility.h>

namespace rocks::plant {

namespace {

// 이만큼의 해 동안 굵어진 것을 retention의 기준으로 삼는다.
constexpr float RetainedYears = 100.0f;
// 삭는 식의 분모가 0이 되지 않게 한다(cm).
constexpr float ThinnestExpected = 0.01f;

class BranchAging {
public:
    BranchAging(const PlantGrowthStep& step, GrowingBranch& branch) noexcept
        : settings_(step.settings), random_(step.random), state_(step.state), branch_(branch),
          first_(step.state.buds[branch.first].growth),
          radius_(step.state.buds[branch.first].point.radius) {
    }

    // 이 가지와 그 아래가 더 자라지 않으면 참이다.
    bool Run() noexcept {
        if (branch_.IsTrunk() || first_.development.generation <= 1 ||
            first_.development.budAge <= 1 || first_.status.isCodominant) {
            return false;
        }

        bool isStopped = !first_.status.isBroken && Shade();
        isStopped |= Age();
        if (isStopped) {
            Stop();
        }

        return isStopped;
    }

private:
    bool IsRetained(float retention) const noexcept {
        return radius_ > settings_.growth.yearlyRadius * RetainedYears * (1.0f - retention);
    }

    bool Shade() noexcept {
        const PlantLightSenescenceSettings& light = settings_.lightSenescence;
        const bool isDark = branch_.hasLight && first_.light.branch < light.threshold;
        first_.development.lightSenescence += isDark ? 1 : 0;
        const int32 years =
            random_.Count(branch_.key, PlantRandomUse::LightYears, light.minYears, light.maxYears);
        const int32 dark = first_.development.lightSenescence;
        branch_.isRemoved |= dark > 0 && dark > years && !IsRetained(light.retention);
        return isDark;
    }

    bool Age() noexcept {
        const PlantAgeSenescenceSettings& age = settings_.ageSenescence;
        if (first_.development.branchAge < age.age) {
            return false;
        }

        ++first_.development.ageSenescence;
        if (IsRetained(age.retention)) {
            return true;
        }

        if (age.mode == PlantAgingMode::Degrade) {
            Degrade(age.degradation);
            return true;
        }

        const int32 years =
            random_.Count(branch_.key, PlantRandomUse::AgeYears, age.minYears, age.maxYears);
        branch_.isRemoved |= first_.development.ageSenescence > years;
        return true;
    }

    void Degrade(float amount) noexcept {
        const uint32 year = state_.branches[branch_.trunk].plantAge;
        const float expected = math::Max(
            settings_.growth.yearlyRadius * static_cast<float>(year - 1), ThinnestExpected);
        for (uint32 at = branch_.first; at != NoPlantIndex; at = state_.buds[at].next) {
            GrowingBud& bud = state_.buds[at];
            const float picked = random_.Value(bud.growth.key, PlantRandomUse::Degradation, year);
            bud.growth.meristem.degradation +=
                math::Clamp(picked - bud.point.radius / expected, 0.0f, 1.0f) * amount;
        }
    }

    void Stop() noexcept {
        for (uint32 at = branch_.first; at != NoPlantIndex; at = state_.buds[at].next) {
            PlantBudGrowth& growth = state_.buds[at].growth;
            growth.development.ageSenescence = first_.development.ageSenescence;
            growth.development.lightSenescence = first_.development.lightSenescence;
            growth.status.isInactive = true;
            growth.meristem.inactive = 1.0f;
        }
    }

    const PlantGrowerSettings& settings_;
    const PlantRandom& random_;
    PlantGrowthState& state_;
    GrowingBranch& branch_;
    PlantBudGrowth& first_;
    float radius_;
};

} // namespace

Result<void> AgePlantBranches(const PlantGrowthStep& step) noexcept {
    PlantGrowthState& state = step.state;
    Array<bool> stopped(state.buds.GetAllocator());
    if (auto sized = stopped.TryResize(state.branches.Size()); !sized) {
        return sized;
    }

    for (usize index = 0; index < state.branches.Size(); ++index) {
        GrowingBranch& branch = state.branches[index];
        stopped[index] = BranchAging(step, branch).Run();
        // 어느 위의 가지라도 멈췄으면 그 아래는 모두 자라지 않는다.
        if (branch.IsTrunk() || !stopped[branch.parent]) {
            continue;
        }

        stopped[index] = true;
        for (uint32 at = branch.first; at != NoPlantIndex; at = state.buds[at].next) {
            state.buds[at].growth.status.isInactive = true;
        }
    }

    return state.Compact();
}

} // namespace rocks::plant
