// 식물을 해마다 키운다(Docs/Design/Foliage 16.5절 — UE ExecuteGrowthCycle).
#include "PlantGrowthState.h"
#include "PlantLeafing.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <Core/Move.h>
#include <PlantGraphTools/Growth/PlantGrowing.h>
#include <PlantGraphTools/Growth/PlantLightField.h>

namespace rocks::plant {

namespace {

// 잎 메시를 정하지 않았을 때의 작은 잎이다(길이 20cm, 너비 12cm의 마름모꼴).
Result<void> BuildPlainLeaf(PlantMesh& leaf) noexcept {
    const Vec3 corners[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(10.0f, -6.0f, 0.0f),
                            Vec3(20.0f, 0.0f, 0.0f), Vec3(10.0f, 6.0f, 0.0f)};
    const uint32 triangles[] = {0, 2, 1, 0, 3, 2};
    return leaf.Build(corners, triangles);
}

class PlantGrower {
public:
    PlantGrower(const PlantGrowerSettings& settings, const PlantGrowthInputs& inputs,
                const CancelToken& cancel, PlantGrowthState& state) noexcept
        : inputs_(inputs), cancel_(cancel), state_(state),
          step_{settings, PlantRandom(settings.randomSeed), state},
          allocator_(state.buds.GetAllocator()), plainLeaf_(allocator_), field_(allocator_),
          segments_(allocator_), shadows_(allocator_), measured_(allocator_),
          lightBuds_(allocator_), exposures_(allocator_), lights_(allocator_) {
    }

    Result<void> Run() noexcept {
        if (auto built = BuildPlainLeaf(plainLeaf_); !built) {
            return built;
        }

        Begin();
        const int32 years = step_.settings.growthCycles;
        for (int32 year = 1; year <= years; ++year) {
            if (auto grown = GrowYear(year == years); !grown) {
                return grown;
            }
        }

        return CheckFinite();
    }

private:
    // 씨앗에 줄기의 설정을 걸고, 이어 키우는 식물의 나이를 다시 센다.
    void Begin() noexcept {
        const PlantGrowerSettings& settings = step_.settings;
        for (GrowingBud& bud : state_.buds) {
            PlantBudGrowth& growth = bud.growth;
            if (state_.PlantAge(bud) > 0) {
                if (settings.ageSenescence.resetOnResume) {
                    growth.development.branchAge = 0;
                    growth.development.ageSenescence = 0;
                    growth.development.lightSenescence = 0;
                }

                continue;
            }

            const Quat offset = TurnAbout(growth.directions.apical,
                                          math::DegreesToRadians(settings.trunkPhyllotaxy.offset));
            growth.directions.axillary = offset.RotateVector(growth.directions.axillary);
            growth.directions.up = offset.RotateVector(growth.directions.up);
            growth.hormones.radical = settings.trunkAuxin.radicalAuxin;
            // 씨앗의 굵기는 seedRadius가 갖는다. 나무는 0에서 굵어진다.
            bud.point.radius = 0.0f;
        }
    }

    Result<void> GrowYear(bool isLast) noexcept {
        if (auto checked = cancel_.CheckCancelled(); !checked) {
            return checked;
        }

        shadows_.Clear();
        const PlantMesh& leaf = inputs_.leafMesh != nullptr ? *inputs_.leafMesh : plainLeaf_;
        if (auto placed = PlacePlantLeaves(step_, leaf, shadows_, cancel_); !placed) {
            return placed;
        }

        CountAge();
        if (auto lit = Light(isLast); !lit) {
            return lit;
        }

        if (step_.settings.isSenescent) {
            if (auto aged = AgePlantBranches(step_); !aged) {
                return aged;
            }
        }

        if (auto grown = SproutPlantBuds(step_); !grown) {
            return grown;
        }

        ThickenPlantWood(step_);
        if (auto bent = BendPlantBranches(step_); !bent) {
            return bent;
        }

        if (auto broken = BreakPlantBranches(step_); !broken) {
            return broken;
        }

        for (GrowingBud& bud : state_.buds) {
            bud.isNew = false;
            bud.isThickened = false;
        }

        return Result<void>::Success();
    }

    void CountAge() noexcept {
        for (GrowingBranch& branch : state_.branches) {
            branch.plantAge += branch.IsTrunk() ? 1 : 0;
        }

        for (GrowingBud& bud : state_.buds) {
            ++bud.growth.development.budAge;
            ++bud.growth.development.branchAge;
        }
    }

    Result<void> Light(bool isLast) noexcept {
        if (auto gathered = GatherShadows(); !gathered) {
            return gathered;
        }

        if (auto built = field_.Build(segments_.View(), shadows_.View()); !built) {
            return built;
        }

        measured_.Clear();
        lightBuds_.Clear();
        for (uint32 index = 0; index < state_.buds.Size(); ++index) {
            const GrowingBud& bud = state_.buds[index];
            // 싹튼 눈의 빛은 마지막 해의 결과에서만 읽는다.
            if (bud.growth.status.isTriggered && !isLast) {
                continue;
            }

            auto added = measured_.TryPushBack(index);
            if (added) {
                added = lightBuds_.TryPushBack({bud.point.position, state_.BranchOf(bud).number});
            }

            if (!added) {
                return added;
            }
        }

        if (auto sized = exposures_.TryResize(measured_.Size()); !sized) {
            return sized;
        }

        if (auto measured =
                field_.Measure(lightBuds_.View(), exposures_.View(), inputs_.scheduler, cancel_);
            !measured) {
            return measured;
        }

        for (usize index = 0; index < measured_.Size(); ++index) {
            PlantBudGrowth& growth = state_.buds[measured_[index]].growth;
            growth.light.available = exposures_[index].available;
            growth.directions.lightOptimal = exposures_[index].optimal;
            growth.directions.lightSuboptimal = exposures_[index].suboptimal;
        }

        return LightBranches();
    }

    Result<void> GatherShadows() noexcept {
        segments_.Clear();
        for (const GrowingBud& bud : state_.buds) {
            if (bud.previous == NoPlantIndex) {
                continue;
            }

            const GrowingBud& before = state_.buds[bud.previous];
            // 가지의 첫 마디는 부모의 굵기가 아니라 자기 굵기다.
            const float radius =
                before.branch == bud.branch ? before.point.radius : bud.point.radius;
            const PlantShadowSegment segment{before.point.position, bud.point.position, radius,
                                             state_.BranchOf(bud).number};
            if (auto added = segments_.TryPushBack(segment); !added) {
                return added;
            }
        }

        for (const PlantObstacle& obstacle : inputs_.obstacles) {
            if (auto added = shadows_.TryPushBack({obstacle.mesh, obstacle.placement, 0}); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 가지 하나의 빛을 모으는 값이다.
    struct BranchLight {
        // 아래 가지 모두의 값이다.
        double sum = 0.0;
        float least = 0.0f;
        uint32 count = 0;

        void Add(float value) noexcept {
            least = count == 0 ? value : math::Min(least, value);
            sum += value;
            ++count;
        }

        void Add(const BranchLight& other) noexcept {
            if (other.count > 0) {
                least = count == 0 ? other.least : math::Min(least, other.least);
                sum += other.sum;
                count += other.count;
            }
        }
    };

    // 아래 가지부터, 아직 싹트지 않은 눈들의 평균과 아래 가지 모두의 값에서 가장 작은 하나를 빼고
    // 평균한다.
    Result<void> LightBranches() noexcept {
        lights_.Clear();
        if (auto sized = lights_.TryResize(state_.branches.Size()); !sized) {
            return sized;
        }

        for (usize index = state_.branches.Size(); index-- > 0;) {
            GrowingBranch& branch = state_.branches[index];
            BranchLight values = lights_[index];
            double sum = 0.0;
            uint32 count = 0;
            for (uint32 at = branch.first; at != NoPlantIndex; at = state_.buds[at].next) {
                const PlantBudGrowth& growth = state_.buds[at].growth;
                if (!growth.status.isTriggered) {
                    sum += growth.light.available;
                    ++count;
                }
            }

            if (count > 0) {
                values.Add(static_cast<float>(sum / count));
            }

            branch.hasLight = values.count > 0;
            if (!branch.hasLight) {
                continue;
            }

            const double kept = values.count > 1 ? values.sum - values.least : values.sum;
            const auto light = static_cast<float>(
                kept / static_cast<double>(values.count > 1 ? values.count - 1 : 1));
            for (uint32 at = branch.first; at != NoPlantIndex; at = state_.buds[at].next) {
                state_.buds[at].growth.light.branch = light;
            }

            if (!branch.IsTrunk()) {
                lights_[branch.parent].Add(lights_[index]);
                lights_[branch.parent].Add(light);
            }
        }

        return Result<void>::Success();
    }

    Result<void> CheckFinite() const noexcept {
        for (const GrowingBud& bud : state_.buds) {
            if (!bud.point.position.IsFinite() || !math::IsFinite(bud.point.radius) ||
                !math::IsFinite(bud.point.lengthFromRoot)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        return Result<void>::Success();
    }

    const PlantGrowthInputs& inputs_;
    const CancelToken& cancel_;
    PlantGrowthState& state_;
    PlantGrowthStep step_;
    Allocator& allocator_;
    PlantMesh plainLeaf_;
    PlantLightField field_;
    Array<PlantShadowSegment> segments_;
    Array<PlantShadowMesh> shadows_;
    // 잴 눈의 색인이다. lightBuds_, exposures_와 같은 자리다.
    Array<uint32> measured_;
    Array<PlantLightBud> lightBuds_;
    Array<PlantBudExposure> exposures_;
    Array<BranchLight> lights_;
};

Result<void> CheckObstacles(Span<const PlantObstacle> obstacles) noexcept {
    for (const PlantObstacle& obstacle : obstacles) {
        if (obstacle.mesh == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> GrowPlants(const PlantGrowerSettings& settings, const PlantGrowthInputs& inputs,
                        PlantSkeleton& skeleton, const CancelToken& cancel) noexcept {
    if (auto valid = PlantGrowerSettings::Validate(settings); !valid) {
        return valid;
    }

    if (auto valid = CheckObstacles(inputs.obstacles); !valid) {
        return valid;
    }

    if (skeleton.points.IsEmpty() && skeleton.branches.IsEmpty()) {
        return Result<void>::Success();
    }

    Allocator& allocator = skeleton.points.GetAllocator();
    PlantGrowthState state(allocator);
    if (auto loaded = state.Load(skeleton); !loaded) {
        return loaded;
    }

    if (auto grown = PlantGrower(settings, inputs, cancel, state).Run(); !grown) {
        return grown;
    }

    PlantSkeleton result(allocator);
    if (auto saved = state.Save(result); !saved) {
        return saved;
    }

    skeleton = Move(result);
    return Result<void>::Success();
}

} // namespace rocks::plant
