#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantGraphVisuals.h"

#include <Core/Math/Color.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <GraphView/GraphVisualRegistry.h>
#include <PlantGraphTools/Graph/PlantGraphNodeRegistry.h>
#include <PlantGraphTools/Graph/PlantNodeType.h>
#include <PlantGraphTools/Graph/PlantPinType.h>
#include <PlantGraphTools/Subgraph/PlantSubgraphNodes.h>

namespace rocks::plant {

namespace {

constexpr LinearColor SeedsPinColor{1.0f, 0.77f, 0.08f, 1.0f};
constexpr LinearColor SkeletonPinColor{0.357667f, 1.0f, 0.06f, 1.0f};
constexpr LinearColor MeshPinColor{0.0f, 0.4f, 0.91f, 1.0f};
constexpr LinearColor PalettePinColor{1.0f, 0.25f, 0.55f, 1.0f};
constexpr LinearColor GrowthPinColor{0.168f, 1.0f, 0.7294f, 1.0f};
constexpr LinearColor BodyPinColor{0.3f, 0.75f, 1.0f, 1.0f};
constexpr LinearColor DistributionPinColor{0.7f, 0.45f, 1.0f, 1.0f};

// 분류의 제목색이다. 표에 없는 분류는 기본색이다.
struct PlantCategoryColor {
    StringView category;
    LinearColor color;
};

constexpr LinearColor DefaultTitleColor{0.25f, 0.45f, 0.75f, 1.0f};
constexpr PlantCategoryColor PlantCategoryColors[] = {
    {"Seeds", {1.0f, 0.6f, 0.1f, 1.0f}},
    {"Edit Skeleton", {0.211f, 0.513f, 0.035f, 1.0f}},
    {"Growth", {0.1f, 0.7f, 0.2f, 1.0f}},
    {"Growth Settings", {0.08f, 0.5f, 0.4f, 1.0f}},
    {"Mesh", {0.05f, 0.35f, 0.85f, 1.0f}},
    {"Mesh Settings", {0.15f, 0.5f, 0.75f, 1.0f}},
    {"Foliage", {0.8f, 0.15f, 0.4f, 1.0f}},
    {"Graft", {0.85f, 0.35f, 0.15f, 1.0f}},
    {"Distribution Settings", {0.5f, 0.25f, 0.8f, 1.0f}}};

// Subgraph에 쓰는 노드의 제목색이다(UE UPVSubgraphSettings). 종류의 표에 없어 따로 등록한다.
constexpr LinearColor SubgraphTitleColor{0.783538f, 0.086500f, 0.064803f, 1.0f};
constexpr StringView SubgraphTypes[] = {PlantGraphInputNodeType, PlantGraphOutputNodeType,
                                        PlantSubgraphNodeType};

LinearColor ColorOfPin(PlantPinType type) noexcept {
    switch (type) {
    case PlantPinType::Seeds:
        return SeedsPinColor;
    case PlantPinType::Skeleton:
        return SkeletonPinColor;
    case PlantPinType::Mesh:
        return MeshPinColor;
    case PlantPinType::FoliagePalette:
    case PlantPinType::GraftPalette:
        return PalettePinColor;
    default:
        break;
    }

    if (IsPlantGrowthSettingsPin(type)) {
        return GrowthPinColor;
    }

    return IsPlantBodySettingsPin(type) ? BodyPinColor : DistributionPinColor;
}

LinearColor TitleColorOfCategory(StringView category) noexcept {
    for (const PlantCategoryColor& each : PlantCategoryColors) {
        if (each.category == category) {
            return each.color;
        }
    }

    return DefaultTitleColor;
}

} // namespace

Result<SharedPtr<const editor::GraphVisualRegistry>>
MakePlantGraphVisuals(Allocator& allocator, const PlantGraphNodeRegistry& nodes) noexcept {
    using Made = Result<SharedPtr<const editor::GraphVisualRegistry>>;
    auto visuals = SharedPtr<editor::GraphVisualRegistry>::TryMake(allocator, allocator);
    if (!visuals) {
        return Made::Failure(visuals.Error());
    }

    LinearColor pins[PlantPinTypeCount];
    for (uint32 type = 0; type < PlantPinTypeCount; ++type) {
        pins[type] = ColorOfPin(static_cast<PlantPinType>(type));
    }

    const Name domain = nodes.Catalog().Domain();
    editor::GraphDomainVisuals colors;
    colors.domain = domain;
    colors.pinTypeColors = pins;
    colors.nodeTitleColor = DefaultTitleColor;
    colors.wireColorMode = editor::GraphWireColorMode::OutputPin;
    if (auto registered = visuals.Value()->RegisterDomain(colors); !registered) {
        return Made::Failure(registered.Error());
    }

    for (const PlantNodeType& type : PlantNodeTypes()) {
        auto name = nodes.Names().TryIntern(type.type);
        if (!name) {
            return Made::Failure(name.Error());
        }

        if (auto set = visuals.Value()->SetNodeTitleColor(domain, name.Value(),
                                                          TitleColorOfCategory(type.category));
            !set) {
            return Made::Failure(set.Error());
        }
    }

    for (const StringView type : SubgraphTypes) {
        if (auto set = visuals.Value()->SetNodeTitleColor(domain, nodes.Catalog().TypeName(type),
                                                          SubgraphTitleColor);
            !set) {
            return Made::Failure(set.Error());
        }
    }

    return Made::Success(SharedPtr<const editor::GraphVisualRegistry>(Move(visuals.Value())));
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
