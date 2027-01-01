#include "PlantBoneNode.h"
#include "PlantExportNode.h"
#include "PlantFoliageNodes.h"
#include "PlantGraftNodes.h"
#include "PlantGrowthNodes.h"
#include "PlantInteractionNode.h"
#include "PlantLayerWork.h"
#include "PlantMeshBuilderNode.h"
#include "PlantNodeWorks.h"
#include "PlantSurfaceNodes.h"

#include <PlantGraph/Body/PlantBranchRadiusSettings.generated.h>
#include <PlantGraph/Body/PlantDisplacementSettings.generated.h>
#include <PlantGraph/Body/PlantMeshDetailSettings.generated.h>
#include <PlantGraph/Body/PlantProfileDetailSettings.generated.h>
#include <PlantGraph/Body/PlantShapingSettings.generated.h>
#include <PlantGraph/Distribution/PlantConditionSettings.generated.h>
#include <PlantGraph/Distribution/PlantHormoneSettings.generated.h>
#include <PlantGraph/Distribution/PlantOrientationSettings.generated.h>
#include <PlantGraph/Distribution/PlantParametricSettings.generated.h>
#include <PlantGraph/Growth/PlantAgeSenescenceSettings.generated.h>
#include <PlantGraph/Growth/PlantFoliageSettings.generated.h>
#include <PlantGraph/Growth/PlantGrowthGravitySettings.generated.h>
#include <PlantGraph/Growth/PlantGrowthSettings.generated.h>
#include <PlantGraph/Growth/PlantLightSenescenceSettings.generated.h>
#include <PlantGraph/Nodes/PlantAuxinNodeSettings.generated.h>
#include <PlantGraph/Nodes/PlantBarkSheetSettings.generated.h>
#include <PlantGraph/Nodes/PlantBifurcationNodeSettings.generated.h>
#include <PlantGraph/Nodes/PlantBoneReductionSettings.generated.h>
#include <PlantGraph/Nodes/PlantCarveSettings.generated.h>
#include <PlantGraph/Nodes/PlantDirectionalNodeSettings.generated.h>
#include <PlantGraph/Nodes/PlantExportSettings.generated.h>
#include <PlantGraph/Nodes/PlantFoliageDistributorSettings.generated.h>
#include <PlantGraph/Nodes/PlantFoliagePaletteSettings.generated.h>
#include <PlantGraph/Nodes/PlantGraftDistributorSettings.generated.h>
#include <PlantGraph/Nodes/PlantGraftPaletteSettings.generated.h>
#include <PlantGraph/Nodes/PlantGravitySettings.generated.h>
#include <PlantGraph/Nodes/PlantGrowerNodeSettings.generated.h>
#include <PlantGraph/Nodes/PlantInteractionSettings.generated.h>
#include <PlantGraph/Nodes/PlantMeshBuilderSettings.generated.h>
#include <PlantGraph/Nodes/PlantProfileNodeSettings.generated.h>
#include <PlantGraph/Nodes/PlantPhototropismNodeSettings.generated.h>
#include <PlantGraph/Nodes/PlantPhyllotaxyNodeSettings.generated.h>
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
    if (auto made = PlantSeedStems(settings, call.inputs[0].value.Seeds(), skeleton, call.cancel);
        !made) {
        return Result<PlantValue>::Failure(made.Error());
    }

    return PlantValue::FromSkeleton(call.allocator, Move(skeleton), call.fault);
}

// 들어온 뼈대의 사본을 Edit로 고친다.
template <class Settings, auto Edit>
Result<PlantValue> RunPlantEdit(const Settings& settings, PlantNodeCall& call) noexcept {
    const PlantValue& input = call.inputs[0].value;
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
constexpr StringView GrowthCategory = "Growth";
constexpr StringView GrowthSettingsCategory = "Growth Settings";
constexpr StringView MeshCategory = "Mesh";
constexpr StringView MeshSettingsCategory = "Mesh Settings";
constexpr StringView FoliageCategory = "Foliage";
constexpr StringView GraftCategory = "Graft";
constexpr StringView DistributionCategory = "Distribution Settings";

// 설정 묶음이 놓이는 범주다.
constexpr StringView CategoryOfLayer(PlantPinType pin) noexcept {
    if (IsPlantDistributionPin(pin)) {
        return DistributionCategory;
    }

    return IsPlantBodySettingsPin(pin) ? MeshSettingsCategory : GrowthSettingsCategory;
}

// 설정 묶음의 핀이다. 거는 곳이 있는 묶음은 여럿을 받는다.
constexpr PlantNodePin LayerPin(StringView key, PlantPinType type,
                                bool allowsMany = false) noexcept {
    return {
        .key = key,
        .type = type,
        .isOptional = true,
        .allowsMany = allowsMany,
        .isAdvanced = true,
    };
}

constexpr PlantNodePin GrowerInputs[] = {
    {.key = "Skeleton", .type = PlantPinType::Skeleton, .isOptional = true},
    LayerPin("Growth", PlantPinType::Growth),
    LayerPin("Phyllotaxy", PlantPinType::Phyllotaxy, true),
    LayerPin("Bifurcation", PlantPinType::Bifurcation, true),
    LayerPin("Auxin", PlantPinType::Auxin, true),
    LayerPin("Phototropism", PlantPinType::Phototropism, true),
    LayerPin("Directional", PlantPinType::Directional, true),
    LayerPin("Gravity", PlantPinType::Gravity),
    LayerPin("Foliage", PlantPinType::Foliage),
    LayerPin("AgeSenescence", PlantPinType::AgeSenescence),
    LayerPin("LightSenescence", PlantPinType::LightSenescence),
};

constexpr PlantNodePin MeshBuilderInputs[] = {
    {"Skeleton", PlantPinType::Skeleton},
    LayerPin("MeshDetails", PlantPinType::MeshDetails),
    LayerPin("BranchRadius", PlantPinType::BranchRadius),
    LayerPin("SkeletonShaping", PlantPinType::SkeletonShaping),
    LayerPin("Profile", PlantPinType::PlantProfile),
    LayerPin("ProfileDetails", PlantPinType::ProfileDetails),
    LayerPin("Displacement", PlantPinType::Displacement),
    LayerPin("BarkSheet", PlantPinType::BarkSheet),
};
static_assert(MeshBuilderInputs[MeshBuilderDisplacementPin].type == PlantPinType::Displacement);

constexpr PlantNodePin MeshInput[] = {{"Mesh", PlantPinType::Mesh}};

constexpr PlantNodePin FoliageDistributorInputs[] = {
    {"Mesh", PlantPinType::Mesh},
    {"FoliagePalette", PlantPinType::FoliagePalette},
    LayerPin("ParametricDistribution", PlantPinType::ParametricDistribution),
    LayerPin("HormoneDistribution", PlantPinType::HormoneDistribution),
    LayerPin("DistributionOrientation", PlantPinType::DistributionOrientation),
    LayerPin("DistributionConditions", PlantPinType::DistributionConditions),
};
static_assert(FoliageDistributorInputs[FoliageDistributorMeshPin].type == PlantPinType::Mesh &&
              FoliageDistributorInputs[FoliageDistributorPalettePin].type ==
                  PlantPinType::FoliagePalette);

// 항목의 수만큼 열린다(OpenGraftPins). PlantGraphCatalog::MaxInputs가 이 수를 담는다.
constexpr PlantNodePin GraftPaletteInputs[] = {
    {.key = "Graft1", .type = PlantPinType::Skeleton, .isOptional = true},
    {.key = "Graft2", .type = PlantPinType::Skeleton, .isOptional = true},
    {.key = "Graft3", .type = PlantPinType::Skeleton, .isOptional = true},
    {.key = "Graft4", .type = PlantPinType::Skeleton, .isOptional = true},
    {.key = "Graft5", .type = PlantPinType::Skeleton, .isOptional = true},
    {.key = "Graft6", .type = PlantPinType::Skeleton, .isOptional = true},
    {.key = "Graft7", .type = PlantPinType::Skeleton, .isOptional = true},
    {.key = "Graft8", .type = PlantPinType::Skeleton, .isOptional = true},
    {.key = "Graft9", .type = PlantPinType::Skeleton, .isOptional = true},
    {.key = "Graft10", .type = PlantPinType::Skeleton, .isOptional = true},
    {.key = "Graft11", .type = PlantPinType::Skeleton, .isOptional = true},
    {.key = "Graft12", .type = PlantPinType::Skeleton, .isOptional = true},
    {.key = "Graft13", .type = PlantPinType::Skeleton, .isOptional = true},
    {.key = "Graft14", .type = PlantPinType::Skeleton, .isOptional = true},
    {.key = "Graft15", .type = PlantPinType::Skeleton, .isOptional = true},
    {.key = "Graft16", .type = PlantPinType::Skeleton, .isOptional = true},
};
static_assert(Span<const PlantNodePin>(GraftPaletteInputs).Size() ==
              PlantGraftPaletteSettings::MaxEntries);

constexpr PlantNodePin GraftDistributorInputs[] = {
    {"Skeleton", PlantPinType::Skeleton},
    {"GraftPalette", PlantPinType::GraftPalette},
    LayerPin("ParametricDistribution", PlantPinType::ParametricDistribution),
    LayerPin("HormoneDistribution", PlantPinType::HormoneDistribution),
    LayerPin("DistributionOrientation", PlantPinType::DistributionOrientation),
    LayerPin("DistributionConditions", PlantPinType::DistributionConditions),
};
static_assert(GraftDistributorInputs[GraftDistributorSkeletonPin].type == PlantPinType::Skeleton &&
              GraftDistributorInputs[GraftDistributorPalettePin].type ==
                  PlantPinType::GraftPalette);

// 다른 노드에 거는 설정 노드의 행이다.
template <class Settings, PlantPinType Pin>
constexpr PlantNodeType LayerRow(StringView type, StringView displayName, StringView keywords,
                                 StringView tooltip) noexcept {
    PlantNodeType row;
    row.type = type;
    row.displayName = displayName;
    row.category = CategoryOfLayer(Pin);
    row.keywords = keywords;
    row.tooltip = tooltip;
    row.output = Pin;
    row.settings = &PlantSettingsSchema<Settings>;
    row.makeWork = &PlantLayerWork<Settings, Pin>::Make;
    return row;
}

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
    {.type = "Plant.ObjectInteraction",
     .displayName = "Object Interaction",
     .category = EditCategory,
     .keywords = "collider avoid trim topiary wall obstacle",
     .tooltip = "Bends plants around meshes, or cuts them where they enter or leave one.",
     .inputs = SkeletonInput,
     .settings = &PlantSettingsSchema<PlantInteractionSettings>,
     .makeWork = &MakeLoadedPlantWork<PlantInteractionWork>},
    {.type = "Plant.Grower",
     .displayName = "Grower",
     .category = GrowthCategory,
     .keywords = "grow tree branch year",
     .tooltip = "Grows plants year by year from seeds, or goes on from grown plants.",
     .inputs = GrowerInputs,
     .settings = &PlantSettingsSchema<PlantGrowerNodeSettings>,
     .makeWork = &MakeLoadedPlantWork<PlantGrowerWork>},
    LayerRow<PlantGrowthSettings, PlantPinType::Growth>(
        "Plant.Growth", "Growth", "length radius gradient generation",
        "Length, radius, and which buds of a Grower grow."),
    LayerRow<PlantPhyllotaxyNodeSettings, PlantPinType::Phyllotaxy>(
        "Plant.Phyllotaxy", "Phyllotaxy", "bud arrangement spiral whorl",
        "How a Grower places buds on the trunk, branches, or leaves."),
    LayerRow<PlantBifurcationNodeSettings, PlantPinType::Bifurcation>(
        "Plant.Bifurcation", "Bifurcation", "split fork", "How the tips of a Grower split."),
    LayerRow<PlantAuxinNodeSettings, PlantPinType::Auxin>(
        "Plant.Auxin", "Auxin", "apical dominance suppress",
        "How the tips of a Grower keep the buds below them from growing."),
    LayerRow<PlantPhototropismNodeSettings, PlantPinType::Phototropism>(
        "Plant.Phototropism", "Phototropism", "light sun", "How a Grower turns toward the light."),
    LayerRow<PlantDirectionalNodeSettings, PlantPinType::Directional>(
        "Plant.Directional", "Directional", "random angle",
        "Random directions of the buds of a Grower."),
    LayerRow<PlantGrowthGravitySettings, PlantPinType::Gravity>(
        "Plant.GrowthGravity", "Growth Gravity", "weight bend break ground",
        "Weight, bending, and breaking while a Grower grows."),
    LayerRow<PlantFoliageSettings, PlantPinType::Foliage>(
        "Plant.Foliage", "Foliage", "leaf shade",
        "Leaves that shade and weigh on the plant of a Grower."),
    LayerRow<PlantAgeSenescenceSettings, PlantPinType::AgeSenescence>(
        "Plant.AgeSenescence", "Age Senescence", "old fall degrade",
        "How old branches of a Grower fall."),
    LayerRow<PlantLightSenescenceSettings, PlantPinType::LightSenescence>(
        "Plant.LightSenescence", "Light Senescence", "shade fall",
        "How shaded branches of a Grower fall."),
    {.type = "Plant.MeshBuilder",
     .displayName = "Mesh Builder",
     .category = MeshCategory,
     .keywords = "trunk branch tube bark material geometry",
     .tooltip = "Turns a plant into a mesh of its trunk and branches.",
     .inputs = MeshBuilderInputs,
     .output = PlantPinType::Mesh,
     .settings = &PlantSettingsSchema<PlantMeshBuilderSettings>,
     .makeWork = &MakeLoadedPlantWork<PlantMeshBuilderWork>},
    LayerRow<PlantMeshDetailSettings, PlantPinType::MeshDetails>(
        "Plant.MeshDetails", "Mesh Details", "divisions sides reduction retention",
        "How finely a Mesh Builder divides branches, and which rings it removes."),
    LayerRow<PlantBranchRadiusSettings, PlantPinType::BranchRadius>(
        "Plant.BranchRadius", "Branch Radius", "thickness da vinci taper",
        "Changes the radius of branches before a Mesh Builder builds them."),
    LayerRow<PlantShapingSettings, PlantPinType::SkeletonShaping>(
        "Plant.SkeletonShaping", "Skeleton Shaping", "noise bend smooth crooked",
        "Bends or smooths branches before a Mesh Builder builds them."),
    {.type = "Plant.PlantProfile",
     .displayName = "Plant Profile",
     .category = MeshSettingsCategory,
     .keywords = "cross section shape trunk buttress flute",
     .tooltip = "Gives the trunk of a Mesh Builder the cross section of a Plant Profile asset.",
     .inputs = {},
     .output = PlantPinType::PlantProfile,
     .settings = &PlantSettingsSchema<PlantProfileNodeSettings>,
     .makeWork = &MakeLoadedPlantWork<PlantProfileWork>},
    LayerRow<PlantProfileDetailSettings, PlantPinType::ProfileDetails>(
        "Plant.ProfileDetails", "Profile Details", "cross section falloff scale",
        "How a Mesh Builder applies a plant profile along branches."),
    {.type = "Plant.Displacement",
     .displayName = "Displacement",
     .category = MeshSettingsCategory,
     .keywords = "height map bark bump push",
     .tooltip = "Pushes the bark of a Mesh Builder in and out with a height map.",
     .inputs = {},
     .output = PlantPinType::Displacement,
     .settings = &PlantSettingsSchema<PlantDisplacementSettings>,
     .makeWork = &MakeLoadedPlantWork<PlantDisplacementWork>},
    {.type = PlantBarkSheetNodeType,
     .displayName = "Bark Sheet",
     .category = MeshSettingsCategory,
     .keywords = "trunk texture atlas bake strip trim",
     .tooltip = "Packs the bark of every generation into one set of textures, so that the whole "
                "plant uses one material.",
     .inputs = {},
     .output = PlantPinType::BarkSheet,
     .settings = &PlantSettingsSchema<PlantBarkSheetSettings>,
     .makeWork = &MakeLoadedPlantWork<PlantBarkSheetWork>},
    {.type = "Plant.BoneReduction",
     .displayName = "Bone Reduction",
     .category = MeshCategory,
     .keywords = "skeleton joint rig wind bend reduce",
     .tooltip = "Decides how many bones bend a plant in the wind.",
     .inputs = MeshInput,
     .output = PlantPinType::Mesh,
     .settings = &PlantSettingsSchema<PlantBoneReductionSettings>,
     .makeWork = &MakePlantWork<PlantBoneReductionSettings, &RunBoneReduction>},
    {.type = PlantExportNodeType,
     .displayName = "Export",
     .category = MeshCategory,
     .keywords = "save asset static skeletal mesh bake write",
     .tooltip = "Makes a mesh asset from a plant when the graph is exported.",
     .inputs = MeshInput,
     .output = PlantPinType::Mesh,
     .hasOutput = false,
     .settings = &PlantSettingsSchema<PlantExportSettings>,
     .makeWork = &MakePlantWork<PlantExportSettings, &RunExport>},
    {.type = "Plant.FoliagePalette",
     .displayName = "Foliage Palette",
     .category = FoliageCategory,
     .keywords = "leaf leaves twig needle flower mesh list",
     .tooltip = "Lists the leaves or twigs that a Foliage Distributor places.",
     .inputs = {},
     .output = PlantPinType::FoliagePalette,
     .settings = &PlantSettingsSchema<PlantFoliagePaletteSettings>,
     .makeWork = &MakeLoadedPlantWork<PlantPaletteWork>},
    {.type = "Plant.FoliageDistributor",
     .displayName = "Foliage Distributor",
     .category = FoliageCategory,
     .keywords = "leaf leaves twig place scatter",
     .tooltip = "Places the foliage of a palette on the branches of a mesh.",
     .inputs = FoliageDistributorInputs,
     .output = PlantPinType::Mesh,
     .settings = &PlantSettingsSchema<PlantFoliageDistributorSettings>,
     .makeWork = &MakePlantWork<PlantFoliageDistributorSettings, &RunFoliageDistributor>},
    {.type = "Plant.GraftPalette",
     .displayName = "Graft Palette",
     .category = GraftCategory,
     .keywords = "branch twig small plant list",
     .tooltip = "Lists the small plants that a Graft Distributor joins to branches.",
     .inputs = GraftPaletteInputs,
     .openInputs = &OpenGraftPins,
     .output = PlantPinType::GraftPalette,
     .settings = &PlantSettingsSchema<PlantGraftPaletteSettings>,
     .makeWork = &MakePlantWork<PlantGraftPaletteSettings, &RunGraftPalette>},
    {.type = "Plant.GraftDistributor",
     .displayName = "Graft Distributor",
     .category = GraftCategory,
     .keywords = "branch twig join attach place scatter",
     .tooltip = "Joins the small plants of a palette to the branches of a plant.",
     .inputs = GraftDistributorInputs,
     .output = PlantPinType::Skeleton,
     .settings = &PlantSettingsSchema<PlantGraftDistributorSettings>,
     .makeWork = &MakePlantWork<PlantGraftDistributorSettings, &RunGraftDistributor>},
    LayerRow<PlantParametricSettings, PlantPinType::ParametricDistribution>(
        "Plant.ParametricDistribution", "Parametric Distribution", "spacing density angle scale",
        "Places that a distributor in Parametric mode uses."),
    LayerRow<PlantHormoneSettings, PlantPinType::HormoneDistribution>(
        "Plant.HormoneDistribution", "Hormone Distribution", "ethylene spacing angle scale",
        "Places that a distributor in Hormone mode uses."),
    LayerRow<PlantOrientationSettings, PlantPinType::DistributionOrientation>(
        "Plant.DistributionOrientation", "Distribution Orientation",
        "aim face roll pitch yaw light", "Directions that a distributor turns instances to."),
    LayerRow<PlantConditionSettings, PlantPinType::DistributionConditions>(
        "Plant.DistributionConditions", "Distribution Conditions",
        "light health height pick choose", "How a distributor picks an entry for each place."),
};

} // namespace

Span<const PlantNodeType> PlantNodeTypes() noexcept {
    return PlantNodeRows;
}

} // namespace rocks::plant
