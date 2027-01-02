// 휜 가지가 부러지고, 남은 끝을 옆 가지가 잇고, 부러진 데가 멈춘다(Docs/Design/Foliage 16.5절의
// 차례 11–13 — UE GravityBreakRoot, BranchBreak, AdoptOrphans, GroundHitBehaviour,
// DeactivateBrokenBuds).
#include "PlantGrowthState.h"

#include <Core/Math/VectorUtility.h>

namespace rocks::plant {

namespace {

// 휘지 않은 마디의 방향도 반올림 때문에 이만큼까지 벌어진다.
constexpr float StraightError = 1.0e-5f;

class PlantBreaker {
public:
    explicit PlantBreaker(const PlantGrowthStep& step) noexcept
        : settings_(step.settings), state_(step.state) {
    }

    Result<void> Run() noexcept {
        Break();
        if (auto compacted = state_.Compact(); !compacted) {
            return compacted;
        }

        if (auto adopted = Adopt(); !adopted) {
            return adopted;
        }

        if (settings_.gravity.groundContact == PlantGroundContact::Remove) {
            RemoveGrounded();
            if (auto compacted = state_.Compact(); !compacted) {
                return compacted;
            }
        }

        return StopBroken();
    }

private:
    const PlantBudGrowth& GrowthOf(uint32 bud) const noexcept {
        return state_.buds[bud].growth;
    }

    // 갈라진 자리에서 처음보다 벌어진 만큼이다.
    bool IsTornAtFork(uint32 bud) const noexcept {
        const PlantBudGrowth& own = GrowthOf(bud);
        const PlantBudGrowth& parent = GrowthOf(state_.buds[bud].previous);
        const float straightness = Dot(own.directions.apical, parent.directions.apical);
        return own.meristem.parentDot - straightness + own.meristem.degradation >
               settings_.gravity.breakThreshold + StraightError;
    }

    // 부러진 끝을 이은 옆 가지의 첫 눈인지다. 붙어 있던 각만큼 처음부터 벌어져 있다.
    static bool IsJoint(const PlantBudGrowth& own, const PlantBudGrowth& before) noexcept {
        return own.development.generation != before.development.generation;
    }

    bool IsSnapped(uint32 bud) const noexcept {
        const PlantBudGrowth& own = GrowthOf(bud);
        const PlantBudGrowth& before = GrowthOf(state_.buds[bud].previous);
        if (own.status.isCodominant) {
            return false;
        }

        if (before.status.isCodominant || IsJoint(own, before)) {
            return IsTornAtFork(bud);
        }

        const bool isDegraded = settings_.ageSenescence.mode == PlantAgingMode::Degrade;
        const float degradation = isDegraded ? before.meristem.degradation : 0.0f;
        return Dot(own.directions.apical, before.directions.apical) - degradation <
               1.0f - settings_.gravity.breakThreshold - StraightError;
    }

    void Break() noexcept {
        for (GrowingBranch& branch : state_.branches) {
            uint32 at = state_.buds[branch.first].next;
            if (branch.IsTrunk()) {
                // 줄기의 첫 마디는 부러지지 않는다.
                at = at != NoPlantIndex ? state_.buds[at].next : at;
            } else if (IsTornAtFork(branch.first)) {
                branch.isRemoved = true;
                continue;
            }

            for (; at != NoPlantIndex; at = state_.buds[at].next) {
                if (IsSnapped(at)) {
                    state_.buds[at].isRemoved = true;
                    state_.buds[state_.buds[at].previous].growth.status.isBrokenTip = true;
                    break;
                }
            }
        }
    }

    // 부러진 끝에 붙은 가지가 있으면 그 가운데 마지막 것이 이 가지를 잇는다.
    Result<void> Adopt() noexcept {
        Allocator& allocator = state_.buds.GetAllocator();
        Array<uint32> attached(allocator);
        Array<uint32> heirs(allocator);
        auto sized = attached.TryResize(state_.buds.Size());
        if (sized) {
            sized = heirs.TryResize(state_.branches.Size());
        }

        if (!sized) {
            return sized;
        }

        for (uint32& branch : attached) {
            branch = NoPlantIndex;
        }

        for (uint32 index = 0; index < state_.branches.Size(); ++index) {
            heirs[index] = index;
            if (!state_.branches[index].IsTrunk()) {
                attached[state_.branches[index].attach] = index;
            }
        }

        bool isAdopted = false;
        for (uint32 index = 0; index < state_.branches.Size(); ++index) {
            GrowingBranch& branch = state_.branches[index];
            if (!branch.IsTrunk()) {
                // 부모가 앞이므로 부모의 이음은 이미 끝났다.
                branch.parent = heirs[branch.parent];
            }

            while (!branch.isRemoved && GrowthOf(branch.last).status.isBrokenTip &&
                   attached[branch.last] != NoPlantIndex) {
                const uint32 orphan = attached[branch.last];
                heirs[orphan] = index;
                Join(index, state_.branches[orphan]);
                isAdopted = true;
            }
        }

        return isAdopted ? state_.Compact() : Result<void>::Success();
    }

    void Join(uint32 adopter, GrowingBranch& orphan) noexcept {
        GrowingBranch& branch = state_.branches[adopter];
        GrowingBud& tip = state_.buds[branch.last];
        tip.growth.status.isBrokenTip = false;
        tip.next = orphan.first;
        PlantBudDirections before = tip.growth.directions;
        for (uint32 at = orphan.first; at != NoPlantIndex; at = state_.buds[at].next) {
            GrowingBud& bud = state_.buds[at];
            PlantBudDirections& ways = bud.growth.directions;
            bud.branch = adopter;
            ways.up = TurnBetween(before.apical, ways.apical).RotateVector(before.up);
            before = ways;
        }

        branch.last = orphan.last;
        orphan.first = NoPlantIndex;
        orphan.last = NoPlantIndex;
        orphan.isRemoved = true;
    }

    void RemoveGrounded() noexcept {
        for (const GrowingBud& bud : state_.buds) {
            GrowingBranch& branch = state_.branches[bud.branch];
            branch.isRemoved |= !branch.IsTrunk() && bud.growth.development.generation > 1 &&
                                bud.point.position.z < state_.GroundHeight(bud);
        }
    }

    // 부러진 끝에서 살아 있는 가지가 붙은 눈까지가 죽는다. 그 가지가 먼저 죽었는지 알아야 하므로
    // 아래의 가지부터 본다.
    Result<void> StopBroken() noexcept {
        Array<bool> isHolding(state_.buds.GetAllocator());
        if (auto sized = isHolding.TryResize(state_.buds.Size()); !sized) {
            return sized;
        }

        for (usize index = state_.branches.Size(); index-- > 0;) {
            const GrowingBranch& branch = state_.branches[index];
            if (GrowthOf(branch.last).status.isBrokenTip) {
                state_.buds[branch.last].growth.status.isBroken = true;
                // 줄기의 밑동은 죽지 않는다.
                const uint32 root = branch.IsTrunk() ? branch.first : branch.attach;
                for (uint32 at = state_.buds[branch.last].previous;
                     branch.last != root && at != root && !isHolding[at];
                     at = state_.buds[at].previous) {
                    state_.buds[at].growth.status.isBroken = true;
                }
            }

            if (!branch.IsTrunk() && !GrowthOf(branch.first).status.isBroken) {
                isHolding[branch.attach] = true;
            }
        }

        const bool isDegraded = settings_.ageSenescence.mode == PlantAgingMode::Degrade;
        for (GrowingBud& bud : state_.buds) {
            PlantBudGrowth& growth = bud.growth;
            if (!growth.status.isBroken) {
                continue;
            }

            growth.status.isInactive = true;
            growth.status.isDormant = false;
            growth.meristem.inactive = 1.0f;
            if (isDegraded) {
                growth.meristem.degradation = 0.0f;
                growth.hormones.apical = 0.0f;
            }
        }

        return Result<void>::Success();
    }

    const PlantGrowerSettings& settings_;
    PlantGrowthState& state_;
};

} // namespace

Result<void> BreakPlantBranches(const PlantGrowthStep& step) noexcept {
    return PlantBreaker(step).Run();
}

} // namespace rocks::plant
