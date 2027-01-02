#include "PlantPreviewValue.h"

#include "PlantPreviewDraft.h"

#include <Core/Math/MathUtility.h>
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>
#include <RenderData/RenderSimpleElements.h>

namespace rocks::plant {

namespace {

PlantPreviewDirections DirectionsOf(const PlantBudDirections& bud) noexcept {
    PlantPreviewDirections directions;
    const auto set = [&directions](PlantPreviewDirection direction, const Vec3& axis) noexcept {
        directions.axes[static_cast<usize>(direction)] = axis;
    };
    set(PlantPreviewDirection::Growth, bud.apical);
    set(PlantPreviewDirection::SideBud, bud.axillary);
    set(PlantPreviewDirection::Light, bud.lightOptimal);
    set(PlantPreviewDirection::Guide, bud.guide);
    return directions;
}

} // namespace

Result<void> GatherPlantValues(const PlantSkeleton& skeleton, PlantPreviewDraft& draft) noexcept {
    draft.hasGrowth = skeleton.HasGrowth() && !skeleton.points.IsEmpty();
    if (auto sized = draft.values.TryReserve(draft.branches.Size()); !sized) {
        return sized;
    }

    if (auto sized = draft.directions.TryReserve(draft.hasGrowth ? draft.branches.Size() : 0);
        !sized) {
        return sized;
    }

    for (const PlantBranch& branch : skeleton.branches) {
        const Span<const uint32> points = skeleton.PointsOf(branch);
        for (usize index = 1; index < points.Size(); ++index) {
            const PlantPoint& point = skeleton.points[points[index]];
            PlantPreviewValues values;
            const auto set = [&values](PlantPreviewValue value, float amount) noexcept {
                values.amounts[static_cast<usize>(value)] = amount;
            };
            set(PlantPreviewValue::Radius, point.radius);
            set(PlantPreviewValue::LengthFromRoot, point.lengthFromRoot);
            set(PlantPreviewValue::Generation, static_cast<float>(branch.generation));
            if (draft.hasGrowth) {
                const PlantBudGrowth& growth = skeleton.growth[points[index]];
                set(PlantPreviewValue::Age, static_cast<float>(growth.development.budAge));
                set(PlantPreviewValue::Light, growth.light.available);
                set(PlantPreviewValue::Ethylene, growth.hormones.ethylene);
                if (auto added = draft.directions.TryPushBack(DirectionsOf(growth.directions));
                    !added) {
                    return added;
                }
            }

            const bool isFirst = draft.values.IsEmpty();
            for (usize value = 0; value < PlantPreviewValueCount; ++value) {
                const float amount = values.amounts[value];
                float& least = draft.least.amounts[value];
                float& most = draft.most.amounts[value];
                least = isFirst ? amount : math::Min(least, amount);
                most = isFirst ? amount : math::Max(most, amount);
            }

            if (auto added = draft.values.TryPushBack(values); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

uint32 PlantValueColor(float amount) noexcept {
    struct Stop {
        float red;
        float green;
        float blue;
    };
    // 파랑, 하늘, 초록, 노랑, 빨강이 같은 간격이다.
    constexpr Stop Stops[] = {{50.0f, 90.0f, 255.0f},
                              {40.0f, 210.0f, 240.0f},
                              {70.0f, 220.0f, 90.0f},
                              {250.0f, 220.0f, 60.0f},
                              {250.0f, 70.0f, 50.0f}};
    constexpr float Last = 4.0f;
    const float at = amount > 0.0f ? math::Min(amount, 1.0f) * Last : 0.0f;
    const auto first = static_cast<uint32>(math::Min(at, Last - 1.0f));
    const float share = at - static_cast<float>(first);
    const Stop& from = Stops[first];
    const Stop& to = Stops[first + 1];
    const auto mix = [share](float a, float b) noexcept {
        return static_cast<uint8>(a + (b - a) * share + 0.5f);
    };
    return render::RenderSimpleColor(mix(from.red, to.red), mix(from.green, to.green),
                                     mix(from.blue, to.blue));
}

} // namespace rocks::plant
