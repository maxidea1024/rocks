// 가지마다의 머티리얼(Docs/Design/Foliage 17.7절 — UE SetBranchUVMaterial, SetUVOffsetAndScale).
#include "PlantTrunkMaterials.h"

#include "../Edits/PlantMeasures.h"
#include "../Growth/PlantRandom.h"
#include "PlantBodyWork.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks::plant {

namespace {

class LayerPicker {
public:
    LayerPicker(const PlantTrunkMaterialSettings& settings, const PlantSkeleton& skeleton,
                Span<const float> baseRadii) noexcept
        : settings_(settings), skeleton_(skeleton), baseRadii_(baseRadii) {
        for (const PlantBranch& branch : skeleton.branches) {
            lastGeneration_ =
                math::Max(lastGeneration_, static_cast<float>(TipGeneration(skeleton, branch)));
        }

        for (usize point = 0; point < skeleton.points.Size(); ++point) {
            const float value = PointValue(static_cast<uint32>(point));
            range_.min = math::Min(range_.min, value);
            range_.max = math::Max(range_.max, value);
        }
    }

    // settings.layers의 색인이다. 항목이 있어야 한다.
    usize LayerOf(usize index) const noexcept {
        const float count = static_cast<float>(settings_.layers.Size());
        const float offset = static_cast<float>(settings_.generationOffset);
        const float first = math::Min(1.0f + offset, count);
        const float generation = GenerationOf(index);
        float layer = first;
        if (settings_.spread == PlantMaterialSpread::Clamp) {
            layer = math::Clamp(generation + offset, first, count);
        } else if (lastGeneration_ > 1.0f) {
            layer = math::Lerp(first, count, (generation - 1.0f) / (lastGeneration_ - 1.0f));
        }

        return static_cast<usize>(math::Floor(layer + 0.5f)) - 1;
    }

private:
    float PointValue(uint32 point) const noexcept {
        if (settings_.mode == PlantMaterialMode::Age && skeleton_.HasGrowth()) {
            return static_cast<float>(skeleton_.growth[point].development.branchAge);
        }

        return skeleton_.points[point].radius;
    }

    // 고른 값을 세대의 수로 바꾼 것이다. 늙고 굵은 쪽이 1이다.
    float GenerationOf(usize index) const noexcept {
        const PlantBranch& branch = skeleton_.branches[index];
        float value = baseRadii_[index];
        switch (settings_.mode) {
        case PlantMaterialMode::Generation:
            return static_cast<float>(TipGeneration(skeleton_, branch));
        case PlantMaterialMode::Age: {
            const Span<const uint32> points = skeleton_.PointsOf(branch);
            value = PointValue(points[math::Min(FirstOwnPoint(branch), points.Size() - 1)]);
            break;
        }
        case PlantMaterialMode::Radius:
            break;
        }

        return math::Lerp(lastGeneration_, 1.0f, FractionWithin(range_, value));
    }

    const PlantTrunkMaterialSettings& settings_;
    const PlantSkeleton& skeleton_;
    Span<const float> baseRadii_;
    float lastGeneration_ = 1.0f;
    Interval<float> range_ = Interval<float>(NumericLimits<float>::Max(), 0.0f);
};

// 항목의 차례대로 슬롯을 만든다. 같은 머티리얼이면 앞의 슬롯을 쓴다. slotOf는 항목마다의 슬롯이다.
Result<void> BuildSlots(const Array<PlantMaterialLayer>& layers, Array<uint32>& slotOf,
                        Array<SoftObjectRef<MaterialBase>>& slots) noexcept {
    for (const PlantMaterialLayer& layer : layers) {
        usize slot = slots.Find(layer.material);
        if (slot >= slots.Size()) {
            slot = slots.Size();
            SoftObjectRef<MaterialBase> material(slots.GetAllocator());
            auto added = material.TryAssign(layer.material);
            if (added) {
                added = slots.TryPushBack(Move(material));
            }

            if (!added) {
                return added;
            }
        }

        if (auto added = slotOf.TryPushBack(static_cast<uint32>(slot)); !added) {
            return added;
        }
    }

    // 항목이 없어도 메시에는 슬롯이 하나 있다.
    return slots.IsEmpty() ? slots.TryPushBack(SoftObjectRef<MaterialBase>(slots.GetAllocator()))
                           : Result<void>::Success();
}

} // namespace

Result<void> ChooseTrunkMaterials(const PlantTrunkMaterialSettings& settings,
                                  const PlantSkeleton& skeleton, Span<const float> baseRadii,
                                  Array<PlantBranchMaterial>& branches,
                                  Array<SoftObjectRef<MaterialBase>>& slots) noexcept {
    if (settings.mode == PlantMaterialMode::Age && !skeleton.HasGrowth()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    branches.Clear();
    slots.Clear();
    Array<uint32> slotOf(branches.GetAllocator());
    auto built = BuildSlots(settings.layers, slotOf, slots);
    if (built) {
        built = branches.TryResize(skeleton.branches.Size());
    }

    if (!built || settings.layers.IsEmpty()) {
        return built;
    }

    const LayerPicker picker(settings, skeleton, baseRadii);
    const PlantRandom random(0);
    for (usize index = 0; index < branches.Size(); ++index) {
        const usize picked = picker.LayerOf(index);
        const PlantMaterialLayer& layer = settings.layers[picked];
        // 자라서 생긴 가지가 아니면 키가 없다.
        const PlantBranch& branch = skeleton.branches[index];
        const uint64 key = branch.key != 0 ? branch.key : branch.number;
        PlantBranchMaterial& material = branches[index];
        material.slot = slotOf[picked];
        material.tiling = layer.vMode;
        material.vScale = layer.vScale;
        material.vOffset =
            layer.vOffset + random.Value(key, PlantRandomUse::MaterialV) * layer.vOffsetRandom;
        material.uOffset =
            layer.uOffset + random.Value(key, PlantRandomUse::MaterialU) * layer.uOffsetRandom;
        material.uRange = layer.uRange;
    }

    return Result<void>::Success();
}

} // namespace rocks::plant
