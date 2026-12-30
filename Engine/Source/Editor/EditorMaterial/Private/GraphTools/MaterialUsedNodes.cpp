#include "MaterialUsedNodes.h"

#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <MaterialCompiler/MaterialCustomOutputs.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/Nodes/Utility/NamedRerouteUsageProperties.generated.h>
#include <MaterialSchema/Nodes/Utility/NamedRerouteUsageProperties.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodeTypeRegistry.h>

// 결과에 쓰이는 노드 찾기다(Docs/Design/MaterialEditor 13.3절 MED62, 14.3절 MED87).
namespace rocks::editor {

namespace {

constexpr StringView UsedResultTypeNames[] = {material::MaterialOutputNodeTypeName,
                                              material::MaterialFunctionOutputNodeTypeName,
                                              material::MaterialLayerOutputNodeTypeName};
static_assert(sizeof(UsedResultTypeNames) / sizeof(StringView) == MaterialResultTypeCount);
constexpr StringView UsedQualitySwitchType = "Material.QualitySwitch";
constexpr StringView UsedTierSwitchType = "Material.CapabilityTierSwitch";
constexpr StringView UsedSwitchParameterType = "Material.StaticSwitchParameter";
constexpr StringView UsedStaticSwitchType = "Material.StaticSwitch";
constexpr StringView UsedStaticSwitchTypeNames[] = {UsedSwitchParameterType, UsedStaticSwitchType};
constexpr StringView UsedStaticBoolType = "Material.StaticBool";
constexpr StringView UsedStaticBoolParameterType = "Material.StaticBoolParameter";

constexpr StringView UsedDefaultPin = "Default";
constexpr StringView UsedTruePin = "A";
constexpr StringView UsedFalsePin = "B";
constexpr StringView UsedValuePin = "Value";
constexpr StringView UsedDeclarationPin = "Input";
constexpr StringView UsedBoolField = "value";
constexpr StringView UsedDefaultField = "defaultValue";

Name FindUsedName(const NamePool& names, StringView text) noexcept {
    const auto found = names.TryFind(text);
    return found ? found.Value() : Name();
}

bool IsSameName(Name name, Name known) noexcept {
    return !known.IsNone() && name == known;
}

// 품질의 입력 핀이다(None이면 비었다).
StringView QualityPin(material::MaterialQualityLevel quality) noexcept {
    switch (quality) {
    case material::MaterialQualityLevel::Low:
        return "Low";
    case material::MaterialQualityLevel::High:
        return "High";
    case material::MaterialQualityLevel::Medium:
        return "Medium";
    case material::MaterialQualityLevel::Epic:
        return "Epic";
    case material::MaterialQualityLevel::None:
        break;
    }

    return {};
}

StringView TierPin(MaterialPreviewTier tier) noexcept {
    switch (tier) {
    case MaterialPreviewTier::Mobile:
        return "ES3_1";
    case MaterialPreviewTier::Sm5:
        return "SM5";
    case MaterialPreviewTier::Sm6:
        return "SM6";
    case MaterialPreviewTier::All:
        break;
    }

    return {};
}

} // namespace

Span<const StringView> MaterialResultTypeNames() noexcept {
    return UsedResultTypeNames;
}

Span<const StringView> MaterialStaticSwitchTypeNames() noexcept {
    return UsedStaticSwitchTypeNames;
}

MaterialUsedNodes::MaterialUsedNodes(const nodegraph::GraphReadView& view,
                                     const MaterialCookCatalog& catalog,
                                     Allocator& allocator) noexcept
    : view_(view), graphs_(view.Document().graphs.View()), catalog_(catalog),
      names_(view.Registry().Names()), allocator_(allocator), starts_(allocator), uses_(allocator),
      pending_(allocator), passed_(allocator),
      usage_(FindUsedName(names_, material::MaterialRerouteUsageNodeTypeName)),
      switches_{.quality = FindUsedName(names_, UsedQualitySwitchType),
                .tier = FindUsedName(names_, UsedTierSwitchType),
                .parameter = FindUsedName(names_, UsedSwitchParameterType),
                .fixed = FindUsedName(names_, UsedStaticSwitchType)} {
    for (usize index = 0; index < MaterialResultTypeCount; ++index) {
        results_[index] = FindUsedName(names_, UsedResultTypeNames[index]);
    }
}

Result<void> MaterialUsedNodes::Walk(const MaterialGraphChoice& choice,
                                     Span<const StringView> alsoFrom) noexcept {
    choice_ = choice;
    followsPins_ = !(choice == MaterialGraphChoice{});
    usize count = 0;
    for (const nodegraph::Graph& graph : graphs_) {
        if (auto pushed = starts_.TryPushBack(count); !pushed) {
            return pushed;
        }

        count += graph.nodes.Size();
    }

    if (auto sized = uses_.TryResize(count); !sized) {
        return sized;
    }

    Array<Name> starts(allocator_);
    for (const StringView& type : alsoFrom) {
        if (auto added = starts.TryPushBack(FindUsedName(names_, type)); !added) {
            return added;
        }
    }

    for (usize graph = 0; graph < graphs_.Size(); ++graph) {
        for (usize node = 0; node < graphs_[graph].nodes.Size(); ++node) {
            const Name type = graphs_[graph].nodes[node].type;
            if (!IsRoot(type) && (type.IsNone() || !starts.Contains(type))) {
                continue;
            }

            if (auto reached = Reach({graph, node}); !reached) {
                return reached;
            }
        }
    }

    while (!pending_.IsEmpty()) {
        const auto reached = pending_.TryPopBack();
        const Result<void> visited =
            reached ? Visit(reached.Value()) : Result<void>::Failure(reached.Error());
        if (!visited) {
            return Result<void>::Failure(visited.Error());
        }
    }

    return Result<void>::Success();
}

bool MaterialUsedNodes::IsRoot(Name type) const noexcept {
    for (const Name& result : results_) {
        if (IsSameName(type, result)) {
            return true;
        }
    }

    if (view_.Registry().IsCommonType(type)) {
        return false;
    }

    const material::MaterialNodeDefinition* definition = catalog_.Catalog().Find(type);
    return definition == nullptr ||
           material::IsMaterialCustomOutputNode(definition->type, &catalog_.Nodes());
}

bool MaterialUsedNodes::IsInner(usize graph) const noexcept {
    return graphs_[graph].role == nodegraph::GraphRole::Collapsed;
}

Optional<MaterialNodeIndex> MaterialUsedNodes::FindIn(usize graph, Guid id) const noexcept {
    const nodegraph::GraphNode* node = view_.FindNode(graphs_[graph], id);
    if (node == nullptr) {
        return {};
    }

    return MaterialNodeIndex{graph, static_cast<usize>(node - graphs_[graph].nodes.View().Data())};
}

Optional<MaterialNodeIndex> MaterialUsedNodes::FindAnywhere(Guid id) const noexcept {
    for (usize graph = 0; graph < graphs_.Size(); ++graph) {
        if (const Optional<MaterialNodeIndex> found = FindIn(graph, id)) {
            return found;
        }
    }

    return {};
}

Optional<MaterialNodeIndex> MaterialUsedNodes::OwnerOf(usize graph) const noexcept {
    for (usize parent = 0; parent < graphs_.Size(); ++parent) {
        if (parent == graph) {
            continue;
        }

        if (const Optional<MaterialNodeIndex> found = FindIn(parent, graphs_[graph].ownerNode)) {
            return found;
        }
    }

    return {};
}

const nodegraph::GraphNode&
MaterialUsedNodes::NodeAt(const MaterialNodeIndex& place) const noexcept {
    return graphs_[place.graph].nodes[place.node];
}

Optional<MaterialNodeIndex> MaterialUsedNodes::SourceOf(const MaterialNodeIndex& place,
                                                        Name pin) const noexcept {
    for (const nodegraph::GraphEdge& edge :
         view_.EdgesInto(graphs_[place.graph], NodeAt(place).id)) {
        if (IsSameName(edge.toPin, pin)) {
            return FindIn(place.graph, edge.fromNode);
        }
    }

    return {};
}

bool MaterialUsedNodes::IsWired(const MaterialNodeIndex& place, Name pin) const noexcept {
    for (const nodegraph::GraphEdge& edge :
         view_.EdgesInto(graphs_[place.graph], NodeAt(place).id)) {
        if (IsSameName(edge.toPin, pin)) {
            return true;
        }
    }

    return false;
}

Result<void> MaterialUsedNodes::Reach(const MaterialNodeIndex& place, Name pin) noexcept {
    MaterialNodeUse& use = uses_[starts_[place.graph] + place.node];
    const bool isNew = use != MaterialNodeUse::Used;
    if (isNew) {
        use = MaterialNodeUse::Used;
        KeepOwners(place.graph);
    }

    const nodegraph::NodeTypeRegistry& registry = view_.Registry();
    const Name type = NodeAt(place).type;
    const bool isPassage = registry.IsCollapsed(type) || registry.IsBoundary(type);
    const ReachedPin reached{.place = place, .pin = followsPins_ && isPassage ? pin : Name()};
    if (reached.pin.IsNone()) {
        return isNew ? pending_.TryPushBack(reached) : Result<void>::Success();
    }

    if (passed_.Contains(reached)) {
        return Result<void>::Success();
    }

    if (auto noted = passed_.TryPushBack(reached); !noted) {
        return noted;
    }

    return pending_.TryPushBack(reached);
}

// graph를 가진 접은 노드를 바깥까지 남긴다.
void MaterialUsedNodes::KeepOwners(usize graph) noexcept {
    while (IsInner(graph)) {
        const Optional<MaterialNodeIndex> owner = OwnerOf(graph);
        // 이미 남기기로 했으면 그 바깥도 남겨 두었다.
        if (!owner || UseOf(*owner) != MaterialNodeUse::Unused) {
            return;
        }

        uses_[starts_[owner->graph] + owner->node] = MaterialNodeUse::Kept;
        graph = owner->graph;
    }
}

// place에서 따라갈 입력에 이어진 노드로 간다.
Result<void> MaterialUsedNodes::ReachInputs(const MaterialNodeIndex& place, Name only) noexcept {
    const Result<FollowedPins> pins = PinsToFollow(place);
    if (!pins) {
        return Result<void>::Failure(pins.Error());
    }

    for (const nodegraph::GraphEdge& edge :
         view_.EdgesInto(graphs_[place.graph], NodeAt(place).id)) {
        if (!only.IsNone() && !(edge.toPin == only)) {
            continue;
        }

        const FollowedPins& followed = pins.Value();
        if (!followed.all && !IsSameName(edge.toPin, followed.chosen) &&
            !IsSameName(edge.toPin, followed.with)) {
            continue;
        }

        const Optional<MaterialNodeIndex> from = FindIn(place.graph, edge.fromNode);
        if (!from) {
            continue;
        }

        if (auto reached = Reach(*from, edge.fromPin); !reached) {
            return reached;
        }
    }

    return Result<void>::Success();
}

// 접은 노드의 출력 pin은 안쪽 Graph.Output의 같은 이름 입력에서 온다.
Result<void> MaterialUsedNodes::ReachInner(Guid owner, Name pin) noexcept {
    for (usize graph = 0; graph < graphs_.Size(); ++graph) {
        if (!IsInner(graph) || !(graphs_[graph].ownerNode == owner)) {
            continue;
        }

        for (usize node = 0; node < graphs_[graph].nodes.Size(); ++node) {
            if (!view_.Registry().IsGraphOutput(graphs_[graph].nodes[node].type)) {
                continue;
            }

            if (auto reached = Reach({graph, node}, pin); !reached) {
                return reached;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> MaterialUsedNodes::Visit(const ReachedPin& reached) noexcept {
    const MaterialNodeIndex& place = reached.place;
    const nodegraph::GraphNode& node = NodeAt(place);
    const nodegraph::NodeTypeRegistry& registry = view_.Registry();
    if (registry.IsCollapsed(node.type)) {
        // 바깥 입력은 안쪽 Graph.Input에 닿을 때 간다.
        return ReachInner(node.id, reached.pin);
    }

    if (registry.IsGraphInput(node.type)) {
        const Optional<MaterialNodeIndex> owner = OwnerOf(place.graph);
        return owner ? ReachInputs(*owner, reached.pin) : Result<void>::Success();
    }

    if (IsSameName(node.type, usage_)) {
        const Result<Optional<MaterialNodeIndex>> declaration = DeclarationOf(node);
        if (!declaration) {
            return Result<void>::Failure(declaration.Error());
        }

        if (declaration.Value()) {
            if (auto declared = Reach(*declaration.Value()); !declared) {
                return declared;
            }
        }
    }

    return ReachInputs(place, reached.pin);
}

Result<Optional<MaterialNodeIndex>>
MaterialUsedNodes::DeclarationOf(const nodegraph::GraphNode& usage) const noexcept {
    using Out = Result<Optional<MaterialNodeIndex>>;
    auto reader = nodegraph::NodePropertyReader::Open(
        allocator_, usage.properties.bytes.View(),
        GeneratedType<material::NamedRerouteUsageProperties>::Schema());
    auto declaration = reader
                           ? reader.Value().ReadGuid(material::MaterialRerouteDeclarationField, {})
                           : Result<Guid>::Failure(reader.Error());
    return declaration ? Out::Success(FindAnywhere(declaration.Value()))
                       : Out::Failure(declaration.Error());
}

MaterialUsedNodes::FollowedPins MaterialUsedNodes::ChosenOrDefault(const MaterialNodeIndex& place,
                                                                   StringView pin) const noexcept {
    const Name chosen = FindUsedName(names_, pin);
    return {.all = false,
            .chosen = IsWired(place, chosen) ? chosen : FindUsedName(names_, UsedDefaultPin),
            .with = {}};
}

Result<MaterialUsedNodes::FollowedPins>
MaterialUsedNodes::PinsToFollow(const MaterialNodeIndex& place) const noexcept {
    using Out = Result<FollowedPins>;
    const nodegraph::GraphNode& node = NodeAt(place);
    if (IsSameName(node.type, switches_.quality)) {
        const StringView pin = QualityPin(choice_.quality);
        return Out::Success(pin.IsEmpty() ? FollowedPins{} : ChosenOrDefault(place, pin));
    }

    if (IsSameName(node.type, switches_.tier)) {
        const StringView pin = TierPin(choice_.tier);
        return Out::Success(pin.IsEmpty() ? FollowedPins{} : ChosenOrDefault(place, pin));
    }

    const bool isParameter = IsSameName(node.type, switches_.parameter);
    if (!choice_.followsStaticSwitches ||
        (!isParameter && !IsSameName(node.type, switches_.fixed))) {
        return Out::Success({});
    }

    Optional<bool> value;
    if (isParameter) {
        const Result<bool> stored = ReadBool(node, UsedDefaultField);
        if (!stored) {
            return Out::Failure(stored.Error());
        }

        value = stored.Value();
    } else {
        const Result<Optional<bool>> found = StaticSwitchValue(place);
        if (!found) {
            return Out::Failure(found.Error());
        }

        value = found.Value();
    }

    if (!value) {
        return Out::Success({});
    }

    return Out::Success({.all = false,
                         .chosen = FindUsedName(names_, *value ? UsedTruePin : UsedFalsePin),
                         .with = isParameter ? Name() : FindUsedName(names_, UsedValuePin)});
}

Result<bool> MaterialUsedNodes::ReadBool(const nodegraph::GraphNode& node,
                                         StringView field) const noexcept {
    const material::MaterialNodeDefinition* definition = catalog_.Catalog().Find(node.type);
    if (definition == nullptr || definition->propertiesSchema == nullptr) {
        return Result<bool>::Failure(ErrorCode::NotFound);
    }

    auto reader = nodegraph::NodePropertyReader::Open(allocator_, node.properties.bytes.View(),
                                                      definition->propertiesSchema());
    return reader ? reader.Value().ReadBool(field, false) : Result<bool>::Failure(reader.Error());
}

Result<Optional<bool>>
MaterialUsedNodes::StaticSwitchValue(const MaterialNodeIndex& place) const noexcept {
    using Out = Result<Optional<bool>>;
    const auto read = [this](const nodegraph::GraphNode& node, StringView field) noexcept {
        const Result<bool> value = ReadBool(node, field);
        return value ? Out::Success(value.Value()) : Out::Failure(value.Error());
    };

    Name pin = FindUsedName(names_, UsedValuePin);
    if (!IsWired(place, pin)) {
        return read(NodeAt(place), UsedDefaultField);
    }

    // 재경유를 거슬러 간다. 고리가 있어도 노드 수만큼만 간다.
    MaterialNodeIndex at = place;
    for (usize step = 0; step < uses_.Size(); ++step) {
        const Optional<MaterialNodeIndex> source = SourceOf(at, pin);
        if (!source) {
            return Out::Success({});
        }

        at = *source;
        const nodegraph::GraphNode& node = NodeAt(at);
        if (IsSameName(node.type, FindUsedName(names_, UsedStaticBoolType))) {
            return read(node, UsedBoolField);
        }

        if (IsSameName(node.type, FindUsedName(names_, UsedStaticBoolParameterType))) {
            return read(node, UsedDefaultField);
        }

        if (view_.Registry().IsReroute(node.type)) {
            pin = FindUsedName(names_, nodegraph::ReroutePinIn);
            continue;
        }

        if (!IsSameName(node.type, usage_)) {
            return Out::Success({});
        }

        const Result<Optional<MaterialNodeIndex>> declaration = DeclarationOf(node);
        if (!declaration || !declaration.Value()) {
            return declaration ? Out::Success({}) : Out::Failure(declaration.Error());
        }

        at = *declaration.Value();
        pin = FindUsedName(names_, UsedDeclarationPin);
    }

    return Out::Success({});
}

} // namespace rocks::editor
