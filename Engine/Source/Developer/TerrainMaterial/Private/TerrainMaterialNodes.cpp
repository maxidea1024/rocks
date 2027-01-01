#include "TerrainNodeLowerings.h"

#include <Core/Move.h>
#include <MaterialSchema/MaterialCustomOutputKind.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <Terrain/Grass/TerrainGrassType.generated.h>
#include <Terrain/Grass/TerrainGrassType.h>
#include <TerrainMaterial/Nodes/TerrainGrassInput.generated.h>
#include <TerrainMaterial/Nodes/TerrainGrassOutputProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerBlendProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerCoordsProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerSampleProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerSwitchProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerWeightProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainPhysicalMaterialInput.generated.h>
#include <TerrainMaterial/Nodes/TerrainPhysicalMaterialOutputProperties.generated.h>
#include <TerrainMaterial/TerrainMaterialNodes.h>

// 지형 머티리얼 노드의 정의다(Docs/Design/Terrain 14.6.3절).
namespace rocks {

namespace {

using material::MaterialAssetReferenceField;
using material::MaterialAssetReferenceRole;
using material::MaterialCustomOutputKind;
using material::MaterialCustomOutputMissing;
using material::MaterialDynamicCustomOutput;
using material::MaterialInput;
using material::MaterialLoweringEntry;
using material::MaterialLoweringTable;
using material::MaterialNode;
using material::MaterialNodeDefinition;
using material::MaterialNodeFlags;
using material::MaterialOutput;
using material::MaterialOutputCheck;
using material::MaterialPinDefinition;
using material::MaterialPinElementField;
using material::MaterialPinFlags;
using material::MaterialPinType;

constexpr StringView TerrainMenuCategory = "Terrain";
// 출력 하나의 성분 수다(weight).
constexpr uint8 TerrainOutputWidth = 1;

constexpr MaterialPinDefinition TerrainAnyResultPins[] = {
    MaterialOutput("Result", MaterialPinType::Any, ""),
};
constexpr MaterialPinDefinition TerrainScalarResultPins[] = {
    MaterialOutput("Result", MaterialPinType::Float1, ""),
};
constexpr MaterialPinDefinition TerrainCoordsResultPins[] = {
    MaterialOutput("Result", MaterialPinType::Float2, ""),
};
constexpr MaterialPinDefinition TerrainLayerWeightPins[] = {
    MaterialInput("Base", MaterialPinType::Any, "Base", {}, MaterialPinFlags::HideValue),
    MaterialInput("Layer", MaterialPinType::Any, "Layer", {}, MaterialPinFlags::HideValue),
    MaterialOutput("Result", MaterialPinType::Any, ""),
};
constexpr MaterialPinDefinition TerrainLayerSwitchPins[] = {
    MaterialInput("LayerUsed", MaterialPinType::Any, "LayerUsed", {},
                  MaterialPinFlags::Required | MaterialPinFlags::HideValue),
    MaterialInput("LayerNotUsed", MaterialPinType::Any, "LayerNotUsed", {},
                  MaterialPinFlags::Required | MaterialPinFlags::HideValue),
    MaterialOutput("Result", MaterialPinType::Any, ""),
};

constexpr MaterialAssetReferenceField TerrainPhysicalMaterialReferences[] = {
    {"inputs[].physicalMaterial", MaterialAssetReferenceRole::PhysicalMaterial,
     &GeneratedType<TerrainPhysicalMaterialInput>::Schema},
};

constexpr MaterialAssetReferenceField TerrainGrassReferences[] = {
    {"grassTypes[].grassType", MaterialAssetReferenceRole::Opaque,
     &GeneratedType<TerrainGrassInput>::Schema, &GeneratedType<TerrainGrassType>::Id},
};

// 편집기가 원소의 id와 이름을 맞춘다. layer 이름은 겹쳐도 된다(UE와 같다).
constexpr MaterialPinElementField TerrainLayerElements[] = {
    {.field = "layers", .elementSchema = &GeneratedType<TerrainBlendLayer>::Schema},
};
constexpr MaterialPinElementField TerrainGrassElements[] = {
    {.field = "grassTypes",
     .elementSchema = &GeneratedType<TerrainGrassInput>::Schema,
     .nameField = "name",
     .emptyName = "Input"},
};
constexpr MaterialPinElementField TerrainPhysicalMaterialElements[] = {
    {.field = "inputs",
     .elementSchema = &GeneratedType<TerrainPhysicalMaterialInput>::Schema,
     .assetField = "physicalMaterial",
     .pinPrefix = terrain_material::TerrainPhysicalMaterialPinPrefix},
};

constexpr MaterialNodeDefinition TerrainNodeDefinitions[] = {
    MaterialNode(TerrainLayerBlendNodeType)
        .Properties(&GeneratedType<TerrainLayerBlendProperties>::Schema)
        .Pins(TerrainAnyResultPins)
        .DynamicPins(&terrain_material::LayerBlendPins)
        .PinElements(TerrainLayerElements)
        .Menu("Terrain Layer Blend", TerrainMenuCategory, "Landscape Weight Height Alpha",
              "Blends terrain paint layers by weight, height or alpha."),
    MaterialNode(TerrainLayerWeightNodeType)
        .Properties(&GeneratedType<TerrainLayerWeightProperties>::Schema)
        .Pins(TerrainLayerWeightPins)
        .Menu("Terrain Layer Weight", TerrainMenuCategory, "Landscape",
              "Adds a layer to the base in proportion to its painted weight."),
    MaterialNode(TerrainLayerSampleNodeType)
        .Properties(&GeneratedType<TerrainLayerSampleProperties>::Schema)
        .Pins(TerrainScalarResultPins)
        .Menu("Terrain Layer Sample", TerrainMenuCategory, "Landscape",
              "Outputs the painted weight of a layer."),
    MaterialNode(TerrainLayerSwitchNodeType)
        .Properties(&GeneratedType<TerrainLayerSwitchProperties>::Schema)
        .Pins(TerrainLayerSwitchPins)
        .Menu("Terrain Layer Switch", TerrainMenuCategory, "Landscape",
              "Selects an input by whether the terrain component has the layer."),
    MaterialNode(TerrainVisibilityMaskNodeType)
        .Pins(TerrainScalarResultPins)
        .Flags(MaterialNodeFlags::MasksOpaqueVariant)
        .LoweringVersion(2)
        .Menu("Terrain Visibility Mask", TerrainMenuCategory, "Landscape Hole Opacity",
              "Outputs 0 where the terrain has a painted hole and 1 elsewhere."),
    MaterialNode(TerrainLayerCoordsNodeType)
        .Properties(&GeneratedType<TerrainLayerCoordsProperties>::Schema)
        .Pins(TerrainCoordsResultPins)
        .Menu("Terrain Coords", TerrainMenuCategory, "Landscape Layer UV Coordinates",
              "Outputs texture coordinates that follow the terrain grid."),
    MaterialNode(TerrainGrassOutputNodeType)
        .Properties(&GeneratedType<TerrainGrassOutputProperties>::Schema)
        .DynamicPins(&terrain_material::GrassOutputPins)
        .AssetReferences(TerrainGrassReferences)
        .PinElements(TerrainGrassElements)
        .NewProperties(&terrain_material::NewGrassOutputProperties)
        .Menu("Terrain Grass Output", TerrainMenuCategory, "Landscape",
              "Outputs the density of each grass type."),
    MaterialNode(TerrainPhysicalMaterialOutputNodeType)
        .Properties(&GeneratedType<TerrainPhysicalMaterialOutputProperties>::Schema)
        .DynamicPins(&terrain_material::PhysicalMaterialOutputPins)
        .AssetReferences(TerrainPhysicalMaterialReferences)
        .PinElements(TerrainPhysicalMaterialElements)
        .Menu("Terrain Physical Material Output", TerrainMenuCategory, "Landscape",
              "Outputs the weight of each physical material."),
};
constexpr Span<const MaterialNodeDefinition> TerrainNodeLists[] = {TerrainNodeDefinitions};

constexpr MaterialCustomOutputKind TerrainCustomOutputs[] = {
    MaterialDynamicCustomOutput(TerrainGrassOutputNodeType, "GrassWeight", "GRASS_WEIGHT",
                                TerrainOutputWidth, MaterialCustomOutputMissing::Zero),
    MaterialDynamicCustomOutput(TerrainPhysicalMaterialOutputNodeType, "PhysicalMaterial",
                                "PHYSICAL_MATERIAL", TerrainOutputWidth,
                                MaterialCustomOutputMissing::Error),
};

// 마지막 값은 늦은 입력이다: 없는 layer의 입력을 번역하지 않는다.
constexpr MaterialLoweringEntry TerrainLoweringEntries[] = {
    {TerrainLayerBlendNodeType, &terrain_material::LowerLayerBlend, true},
    {TerrainLayerWeightNodeType, &terrain_material::LowerLayerWeight, true},
    {TerrainLayerSampleNodeType, &terrain_material::LowerLayerSample},
    {TerrainLayerSwitchNodeType, &terrain_material::LowerLayerSwitch, true},
    {TerrainVisibilityMaskNodeType, &terrain_material::LowerVisibilityMask},
    {TerrainLayerCoordsNodeType, &terrain_material::LowerLayerCoords},
};
constexpr MaterialOutputCheck TerrainOutputChecks[] = {
    {TerrainGrassOutputNodeType, &terrain_material::CheckGrassOutput},
    {TerrainPhysicalMaterialOutputNodeType, &terrain_material::CheckPhysicalMaterialOutput},
};
constexpr MaterialLoweringTable TerrainLowerings{TerrainLoweringEntries, TerrainOutputChecks};

} // namespace

material::MaterialNodeModuleDesc TerrainMaterialNodes(ModuleLease lease) noexcept {
    material::MaterialNodeModuleDesc desc;
    desc.name = "TerrainMaterial";
    desc.definitions = TerrainNodeLists;
    desc.customOutputs = TerrainCustomOutputs;
    desc.lowerings = &TerrainLowerings;
    desc.lease = Move(lease);
    return desc;
}

} // namespace rocks
