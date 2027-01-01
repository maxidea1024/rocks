#include "PlantNodeWorks.h"

#include <PlantGraph/Nodes/PlantCarveSettings.generated.h>
#include <PlantGraph/Nodes/PlantGravitySettings.generated.h>
#include <PlantGraph/Nodes/PlantPointScatterSettings.generated.h>
#include <PlantGraph/Nodes/PlantRadiusSettings.generated.h>
#include <PlantGraph/Nodes/PlantRemoveBranchesSettings.generated.h>
#include <PlantGraph/Nodes/PlantRotateBranchesSettings.generated.h>
#include <PlantGraph/Nodes/PlantScaleSettings.generated.h>
#include <PlantGraph/Nodes/PlantSeedSettings.generated.h>
#include <PlantGraph/Nodes/PlantSimplifySettings.generated.h>
#include <PlantGraph/Nodes/PlantSlopeSettings.generated.h>
#include <PlantGraphTools/Edits/PlantSkeletonEdits.h>
#include <PlantGraphTools/Graph/PlantNodeType.h>
#include <PlantGraphTools/Seeds/PlantSeeding.h>

// 식물 그래프의 노드 종류 표다(Docs/Design/Foliage 15.4절).
namespace rocks::plant {

namespace {

Result<PlantValue> RunPointScatter(const PlantPointScatterSettings& settings,
                                   PlantNodeCall& call) noexcept {
    PlantSeeds seeds(call.allocator);
    uint32 missing = 0;
    if (auto placed = ScatterPlantSeeds(settings, seeds, missing); !placed) {
        return Result<PlantValue>::Failure(placed.Error());
    }

    if (missing > 0) {
        if (auto warned = call.warnings.TryPushBack(
                {.kind = PlantGraphProblemKind::FewerSeeds, .count = missing});
            !warned) {
            return Result<PlantValue>::Failure(warned.Error());
        }
    }

    return PlantValue::FromSeeds(call.allocator, Move(seeds));
}

Result<PlantValue> RunSeedGenerator(const PlantSeedSettings& settings,
                                    PlantNodeCall& call) noexcept {
    PlantSkeleton skeleton(call.allocator);
    if (auto made = PlantSeedStems(settings, call.inputs[0].Seeds(), skeleton, call.cancel);
        !made) {
        return Result<PlantValue>::Failure(made.Error());
    }

    return PlantValue::FromSkeleton(call.allocator, Move(skeleton), call.fault);
}

// 들어온 뼈대의 사본을 Edit로 고친다.
template <class Settings, auto Edit>
Result<PlantValue> RunPlantEdit(const Settings& settings, PlantNodeCall& call) noexcept {
    const PlantValue& input = call.inputs[0];
    PlantSkeleton skeleton(call.allocator);
    if (auto copied = skeleton.CopyFrom(input.Skeleton()); !copied) {
        return Result<PlantValue>::Failure(copied.Error());
    }

    if (auto edited = Edit(settings, input.Tree(), skeleton); !edited) {
        return Result<PlantValue>::Failure(edited.Error());
    }

    return PlantValue::FromSkeleton(call.allocator, Move(skeleton), call.fault);
}

constexpr PlantNodePin SeedsInput[] = {{"Seeds", PlantPinType::Seeds}};
constexpr PlantNodePin SkeletonInput[] = {{"Skeleton", PlantPinType::Skeleton}};
constexpr StringView SeedCategory = "Seeds";
constexpr StringView EditCategory = "Edit Skeleton";

// 뼈대를 고치는 노드의 행이다.
template <class Settings, auto Edit>
constexpr PlantNodeType EditRow(StringView type, StringView displayName, StringView keywords,
                                StringView tooltip) noexcept {
    PlantNodeType row;
    row.type = type;
    row.displayName = displayName;
    row.category = EditCategory;
    row.keywords = keywords;
    row.tooltip = tooltip;
    row.inputs = SkeletonInput;
    row.settings = &PlantSettingsSchema<Settings>;
    row.makeWork = &MakePlantWork<Settings, &RunPlantEdit<Settings, Edit>>;
    return row;
}

constexpr PlantNodeType PlantNodeRows[] = {
    {.type = PlantPointScatterNode,
     .displayName = "Point Scatter",
     .category = SeedCategory,
     .keywords = "seed place distribute random",
     .tooltip = "Scatters the places where plants start.",
     .inputs = {},
     .output = PlantPinType::Seeds,
     .settings = &PlantSettingsSchema<PlantPointScatterSettings>,
     .makeWork = &MakePlantWork<PlantPointScatterSettings, &RunPointScatter>},
    {.type = PlantSeedGeneratorNode,
     .displayName = "Seed Generator",
     .category = SeedCategory,
     .keywords = "sprout trunk start",
     .tooltip = "Starts a trunk at every seed, leaning away from the other seeds.",
     .inputs = SeedsInput,
     .settings = &PlantSettingsSchema<PlantSeedSettings>,
     .makeWork = &MakePlantWork<PlantSeedSettings, &RunSeedGenerator>},
    EditRow<PlantGravitySettings, &BendPlantByGravity>(
        "Plant.Gravity", "Gravity", "bend droop light phototropism",
        "Bends thin branches down, or toward the light."),
    EditRow<PlantSlopeSettings, &TiltPlantOnSlope>(
        "Plant.Slope", "Slope", "tilt hill lean",
        "Tilts the base to a slope while the tips stay upright."),
    EditRow<PlantScaleSettings, &ScalePlant>("Plant.Scale", "Scale", "size resize",
                                             "Scales every plant around its base."),
    EditRow<PlantCarveSettings, &CarvePlant>("Plant.Carve", "Carve", "cut trim shorten",
                                             "Cuts the plant off from its tips or from its base."),
    EditRow<PlantRemoveBranchesSettings, &RemovePlantBranches>(
        "Plant.RemoveBranches", "Remove Branches", "prune delete thin",
        "Removes short, thin, shaded, young or outermost branches."),
    EditRow<PlantRotateBranchesSettings, &RotatePlantBranches>(
        "Plant.RotateBranches", "Rotate Branches", "twist turn",
        "Turns branches around the branch they grow from."),
    EditRow<PlantSimplifySettings, &SimplifyPlant>("Plant.Simplify", "Simplify", "reduce points",
                                                   "Removes points that hardly change the shape."),
    EditRow<PlantRadiusSettings, &RecomputePlantRadius>(
        "Plant.RecomputeRadius", "Recompute Radius", "thickness point scale taper",
        "Decides the thickness of the branches again."),
};

} // namespace

Span<const PlantNodeType> PlantNodeTypes() noexcept {
    return PlantNodeRows;
}

} // namespace rocks::plant
