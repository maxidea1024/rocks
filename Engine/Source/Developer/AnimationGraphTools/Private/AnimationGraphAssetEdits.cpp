#include "AnimationAimOffsetNodes.h"
#include "AnimationGraphPlacement.h"
#include "AnimationNodeNames.h"

#include <AnimationGraph/AnimationGraphRole.h>
#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphAssetEdits.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraphTools/AnimationGraphNodeEdits.h>
#include <AnimationGraphTools/AnimationGraphSignature.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraph/NodeTypeDescriptor.h>
#include <NodeGraph/UniqueNodeName.h>
#include <NodeGraphTools/GraphActions.h>

namespace rocks {

namespace animation_graph_asset_edits {

using Block = AnimationAssetDropBlock;
using Action = AnimationAssetDropAction;
using Kind = AnimationDroppedKind;

constexpr auto StateGraphRole = static_cast<uint32>(AnimationGraphRole::State);
constexpr StringView ClipField = "clip";
constexpr StringView BlendField = "blend";
constexpr StringView GraphField = "graph";
constexpr StringView LoopField = "loop";
constexpr StringView AdditivePin = "Additive";
// 상태 안에 만드는 노드가 결과에서 떨어진 거리다.
constexpr float StateNodeDistance = 300.0f;

// 여럿을 늘어놓는 간격이다. 만들기 전에는 노드의 크기를 모른다.
constexpr float StackHeight(Kind kind) noexcept {
    switch (kind) {
    case Kind::Blend:
    case Kind::MeshAdditiveBlend:
        return 208.0f;
    case Kind::Graph:
        return 160.0f;
    case Kind::Clip:
    case Kind::Other:
        break;
    }

    return 128.0f;
}

constexpr float StateStackHeight = 96.0f;

constexpr StringView NodeKeyOf(Kind kind) noexcept {
    switch (kind) {
    case Kind::Clip:
        return AnimationClipNodeKey;
    case Kind::Blend:
    case Kind::MeshAdditiveBlend:
        return AnimationBlendNodeKey;
    case Kind::Graph:
        return AnimationCallGraphNodeKey;
    case Kind::Other:
        break;
    }

    return StringView();
}

constexpr StringView NodeFieldOf(Kind kind) noexcept {
    switch (kind) {
    case Kind::Clip:
        return ClipField;
    case Kind::Blend:
    case Kind::MeshAdditiveBlend:
        return BlendField;
    case Kind::Graph:
        return GraphField;
    case Kind::Other:
        break;
    }

    return StringView();
}

// type의 노드에서 asset을 쓰는 하나뿐인 칸이다. 없거나 여럿이면 빈 글이다.
StringView FindField(const AnimationNodeType& type, const AnimationDroppedAsset& asset) noexcept {
    const bool isBlend = asset.kind == Kind::Blend || asset.kind == Kind::MeshAdditiveBlend;
    if ((type.key == AnimationClipNodeKey || type.key == AnimationClipSampleNodeKey)) {
        return asset.kind == Kind::Clip ? ClipField : StringView();
    }

    if (type.key == AnimationBlendNodeKey || type.key == AnimationBlendSampleNodeKey) {
        return isBlend ? BlendField : StringView();
    }

    if (type.kind == AnimationNodeKind::CallGraph) {
        return asset.kind == Kind::Graph ? GraphField : StringView();
    }

    // 엔진이 아는 에셋도 쓰는 노드면 칸이 여럿이다.
    if (type.collectReferences != nullptr || type.assetFields.Size() != 1 ||
        !(type.assetFields[0].assetType() == asset.type)) {
        return StringView();
    }

    return type.assetFields[0].field;
}

Vec2 Snap(Vec2 position) noexcept {
    return {math::GridSnap(position.x, nodegraph::GraphActionSnap),
            math::GridSnap(position.y, nodegraph::GraphActionSnap)};
}

// ---- 판정 ----

class DropPlanner {
public:
    DropPlanner(const AnimationGraphAssetContext& context, const AnimationAssetDropSpot& spot,
                Span<const AnimationDroppedAsset> assets) noexcept
        : context_(context), catalog_(context.nodes.Catalog()), assets_(assets) {
        plan_.spot = spot;
    }

    Result<AnimationAssetDropPlan> Plan() noexcept {
        const nodegraph::Graph* const graph = context_.view.FindGraph(plan_.spot.graph);
        const nodegraph::Graph* const owner =
            graph != nullptr ? nodegraph::FindContextGraph(context_.view.Document(), *graph)
                             : nullptr;
        if (assets_.IsEmpty() || owner == nullptr) {
            return Planned::Failure(assets_.IsEmpty() ? ErrorCode::InvalidArgument
                                                      : ErrorCode::NotFound);
        }

        if (plan_.spot.node) {
            return PlanNode(*graph, *plan_.spot.node);
        }

        for (const AnimationDroppedAsset& asset : assets_) {
            if (asset.kind == Kind::Other) {
                return Refuse(Block::NotPlayable);
            }
        }

        const Optional<AnimationGraphRole> role = AnimationRoleOf(*owner);
        if (plan_.spot.pin) {
            return PlanPin(*graph);
        }

        if (role && *role == AnimationGraphRole::StateMachine) {
            return Accept(Action::CreateStates);
        }

        const AnimationNodeType* const clip =
            catalog_.Find(catalog_.FindName(AnimationClipNodeKey));
        return role && clip != nullptr && CanPlaceAnimationNode(*role, *clip)
                   ? Accept(Action::Create)
                   : Refuse(Block::NotHere);
    }

private:
    using Planned = Result<AnimationAssetDropPlan>;

    Planned Accept(Action action) noexcept {
        plan_.action = action;
        plan_.block = Block::None;
        return Planned::Success(plan_);
    }

    Planned Refuse(Block block) noexcept {
        plan_.action = Action::None;
        plan_.block = block;
        return Planned::Success(plan_);
    }

    Planned PlanPin(const nodegraph::Graph& graph) noexcept {
        const nodegraph::GraphMenuPin& pin = *plan_.spot.pin;
        const nodegraph::GraphNode* const node = context_.view.FindNode(graph, pin.pin.node);
        if (node == nullptr) {
            return Planned::Failure(ErrorCode::NotFound);
        }

        nodegraph::PinList pins(context_.allocator);
        if (auto collected = context_.view.CollectPins(graph, *node, pins); !collected) {
            return collected.Error() == ErrorCode::NotFound ? Refuse(Block::NotPoseInput)
                                                            : Planned::Failure(collected.Error());
        }

        bool isPoseInput = false;
        for (const nodegraph::PinDescriptor& each : pins.View()) {
            isPoseInput =
                isPoseInput || (each.key == pin.pin.pin && pin.direction == each.direction &&
                                each.direction == nodegraph::PinDirection::Input &&
                                each.type == static_cast<uint32>(AnimationPinType::Pose));
        }

        if (!isPoseInput) {
            return Refuse(Block::NotPoseInput);
        }

        return assets_.Size() == 1 ? Accept(Action::Connect) : Refuse(Block::OneOnly);
    }

    Planned PlanNode(const nodegraph::Graph& graph, Guid id) noexcept {
        const nodegraph::GraphNode* const node = context_.view.FindNode(graph, id);
        if (node == nullptr) {
            return Planned::Failure(ErrorCode::NotFound);
        }

        const AnimationNodeType* const type = catalog_.Find(node->type);
        if (type != nullptr && type->kind == AnimationNodeKind::State) {
            return PlanState(id);
        }

        return PlanChange(graph.id, *node, Block::NodeUsesOther);
    }

    // node의 에셋을 바꾼다. 다른 에셋을 쓰는 노드면 까닭이 other다.
    Planned PlanChange(Guid graph, const nodegraph::GraphNode& node, Block other) noexcept {
        const AnimationNodeType* const type = catalog_.Find(node.type);
        const StringView field = type != nullptr && node.typeSchemaVersion == type->version
                                     ? FindField(*type, assets_[0])
                                     : StringView();
        if (field.IsEmpty()) {
            return Refuse(other);
        }

        if (assets_.Size() != 1) {
            return Refuse(Block::OneOnly);
        }

        auto reader =
            OpenAnimationNodeProperties(*type, node.properties.bytes.View(), context_.allocator);
        const auto current =
            reader ? reader.Value().ReadGuid(field, Guid{}) : Result<Guid>::Failure(reader.Error());
        if (!current) {
            return Planned::Failure(current.Error());
        }

        plan_.target = {graph, node.id};
        plan_.current = AssetId{current.Value()};
        return plan_.current == assets_[0].asset ? Refuse(Block::SameAsset)
                                                 : Accept(Action::Change);
    }

    Planned PlanState(Guid state) noexcept {
        for (const AnimationDroppedAsset& asset : assets_) {
            if (asset.kind == Kind::Other) {
                return Refuse(Block::StateUsesOther);
            }
        }

        if (assets_.Size() != 1) {
            return Refuse(Block::OneOnly);
        }

        const nodegraph::Graph* const inside =
            nodegraph::FindOwnedGraph(context_.view.Document(), state, StateGraphRole);
        const nodegraph::GraphNode* const result =
            inside != nullptr ? FindResult(*inside) : nullptr;
        if (result == nullptr) {
            return Planned::Failure(ErrorCode::NotFound);
        }

        const nodegraph::GraphNode* source = result;
        // 재경유의 순환은 문서의 불변식이 막는다. 노드의 수로 한 번 더 막는다.
        for (usize step = 0; step <= inside->nodes.Size(); ++step) {
            const Span<const nodegraph::GraphEdge> into =
                context_.view.EdgesInto(*inside, source->id);
            if (into.IsEmpty()) {
                return Accept(Action::FillState);
            }

            source = context_.view.FindNode(*inside, into[0].fromNode);
            if (source == nullptr) {
                return Planned::Failure(ErrorCode::NotFound);
            }

            if (!context_.view.Registry().IsReroute(source->type)) {
                break;
            }
        }

        return PlanChange(inside->id, *source, Block::StateUsesOther);
    }

    const nodegraph::GraphNode* FindResult(const nodegraph::Graph& graph) const noexcept {
        const Name output = catalog_.FindName(AnimationOutputNodeKey);
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.type == output) {
                return &node;
            }
        }

        return nullptr;
    }

    const AnimationGraphAssetContext& context_;
    const AnimationGraphCatalog& catalog_;
    Span<const AnimationDroppedAsset> assets_;
    AnimationAssetDropPlan plan_;
};

// ---- 명령 ----

// 만든 노드와 자세를 내는 핀이다.
struct MadeNode {
    Guid node{};
    Name output{};
};

class DropBuilder {
public:
    DropBuilder(const AnimationGraphAssetContext& context, const AnimationAssetDropPlan& plan,
                Span<const AnimationDroppedAsset> assets, nodegraph::GraphIdSource& ids,
                nodegraph::GraphCommandList& out, AnimationAssetDropResult& result) noexcept
        : context_(context), catalog_(context.nodes.Catalog()), names_(context.nodes.Names()),
          allocator_(context.allocator), plan_(plan), assets_(assets), ids_(ids), out_(out),
          result_(result), stateNames_(allocator_), callNames_(allocator_) {
    }

    Result<void> Build() noexcept {
        result_.nodes.Clear();
        result_.lostConnections = 0;
        for (const AnimationDroppedAsset& asset : assets_) {
            if (asset.kind == Kind::Graph && asset.signature == nullptr) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        switch (plan_.action) {
        case Action::None:
            break;
        case Action::Create:
        case Action::Connect:
            return Place();
        case Action::Change:
            return Change();
        case Action::CreateStates:
            return PlaceStates();
        case Action::FillState:
            return Fill();
        }

        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

private:
    using Properties = Result<Array<uint8>>;

    // ---- 그래프의 빈 곳과 핀 ----

    Result<void> Place() noexcept {
        Vec2 position = plan_.spot.point;
        for (const AnimationDroppedAsset& asset : assets_) {
            nodegraph::GraphMenuQuery query{.view = &context_.view,
                                            .layout = &context_.layout,
                                            .graph = plan_.spot.graph,
                                            .position = position,
                                            .fromPins = {}};
            if (plan_.spot.pin) {
                query.fromPins = Span<const nodegraph::GraphMenuPin>(&*plan_.spot.pin, 1);
            }

            const bool isAimOffset =
                asset.kind == Kind::MeshAdditiveBlend && !IsAdditiveInput(plan_.spot);
            auto properties = MakeProperties(asset);
            if (!properties) {
                return Result<void>::Failure(properties.Error());
            }

            if (isAimOffset) {
                auto made = BuildAnimationAimOffsetNodes(query, catalog_, properties.Value().View(),
                                                         ids_, allocator_, out_);
                if (!made) {
                    return Result<void>::Failure(made.Error());
                }

                const Guid nodes[] = {made.Value().apply, made.Value().blend};
                if (auto noted = result_.nodes.TryAppend(Span<const Guid>(nodes)); !noted) {
                    return noted;
                }
            } else {
                auto made = nodegraph::BuildPlaceNodeCommands(
                    query, catalog_.FindName(NodeKeyOf(asset.kind)), properties.Value().View(),
                    ids_, allocator_, out_);
                auto noted = made ? result_.nodes.TryPushBack(made.Value())
                                  : Result<void>::Failure(made.Error());
                if (!noted) {
                    return noted;
                }
            }

            position.y += StackHeight(asset.kind);
        }

        return Result<void>::Success();
    }

    // Apply Additive의 가산 입력이면 블렌드만 잇는다.
    bool IsAdditiveInput(const AnimationAssetDropSpot& spot) const noexcept {
        const nodegraph::Graph* const graph = context_.view.FindGraph(spot.graph);
        const nodegraph::GraphNode* const node =
            spot.pin && graph != nullptr ? context_.view.FindNode(*graph, spot.pin->pin.node)
                                         : nullptr;
        const AnimationNodeType* const type = node != nullptr ? catalog_.Find(node->type) : nullptr;
        auto additive = names_.TryIntern(AdditivePin);
        return type != nullptr && type->key == AnimationApplyAdditiveNodeKey && additive &&
               spot.pin->pin.pin == additive.Value();
    }

    // ---- 노드의 에셋 ----

    Result<void> Change() noexcept {
        const nodegraph::Graph* const graph = context_.view.FindGraph(plan_.target.graph);
        const nodegraph::GraphNode* const node =
            graph != nullptr ? context_.view.FindNode(*graph, plan_.target.node) : nullptr;
        const AnimationNodeType* const type = node != nullptr ? catalog_.Find(node->type) : nullptr;
        if (type == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        const AnimationDroppedAsset& asset = assets_[0];
        const StringView field = FindField(*type, asset);
        if (field.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto reader = OpenAnimationNodeProperties(*type, node->properties.bytes.View(), allocator_);
        if (!reader) {
            return Result<void>::Failure(reader.Error());
        }

        const StringView changed[] = {field};
        nodegraph::NodePropertyWriter writer(allocator_, type->properties());
        auto written = writer.CopyFieldsExcept(reader.Value(), changed);
        written = written ? writer.WriteGuid(field, asset.asset.value) : Move(written);
        auto properties = written ? writer.Finish() : Properties::Failure(written.Error());
        if (!properties) {
            return Result<void>::Failure(properties.Error());
        }

        if (type->kind == AnimationNodeKind::CallGraph) {
            const AnimationGraphNodeContext edit{context_.view.Document(), context_.layout,
                                                 catalog_, names_, allocator_};
            auto lost = BuildAnimationCallGraphChange(edit, plan_.target, *asset.signature,
                                                      properties.Value(), out_);
            if (!lost) {
                return Result<void>::Failure(lost.Error());
            }

            result_.lostConnections = lost.Value();
        }

        if (auto set = out_.SetNodeProperties(plan_.target.graph, plan_.target.node,
                                              properties.Value().View());
            !set) {
            return set;
        }

        return result_.nodes.TryPushBack(*plan_.spot.node);
    }

    // ---- 상태 ----

    Result<void> PlaceStates() noexcept {
        const nodegraph::Graph* const machine = context_.view.FindGraph(plan_.spot.graph);
        const Name stateName = catalog_.FindName(AnimationStateNodeKey);
        const AnimationNodeType* const state = catalog_.Find(stateName);
        if (machine == nullptr || state == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (auto collected = CollectAnimationNodeNamesIn(*machine, AnimationNodeKind::State,
                                                         catalog_, allocator_, stateNames_);
            !collected) {
            return collected;
        }

        Vec2 position = Snap(plan_.spot.point);
        for (const AnimationDroppedAsset& asset : assets_) {
            nodegraph::NodePropertyWriter writer(allocator_, state->properties());
            auto named = WriteName(asset.name, AnimationStateDefaultName, stateNames_, writer);
            auto properties = named ? writer.Finish() : Properties::Failure(named.Error());
            if (!properties) {
                return Result<void>::Failure(properties.Error());
            }

            auto made = AddNode(machine->id, stateName, *state, Move(properties.Value()), position);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            const usize first = out_.Size();
            if (auto owned = nodegraph::AppendOwnedGraphs(context_.view, stateName, made.Value(),
                                                          ids_, out_);
                !owned) {
                return owned;
            }

            // 하위 그래프와 결과의 id는 방금 더한 명령에 있다.
            const nodegraph::GraphCommand* const result = FindResult(first);
            if (result == nullptr) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            const Guid inside = result->graph;
            const Guid output = result->nodeData.id;
            const Vec2 at = result->layout.position;
            if (auto filled = FillGraph(inside, output, at, asset); !filled) {
                return filled;
            }

            if (auto noted = result_.nodes.TryPushBack(made.Value()); !noted) {
                return noted;
            }

            position.y += StateStackHeight;
        }

        return Result<void>::Success();
    }

    const nodegraph::GraphCommand* FindResult(usize first) const noexcept {
        const Name output = catalog_.FindName(AnimationOutputNodeKey);
        const Span<const nodegraph::GraphCommand> commands = out_.View();
        for (usize index = first; index < commands.Size(); ++index) {
            if (commands[index].kind == nodegraph::GraphCommandKind::AddNode &&
                commands[index].nodeData.type == output) {
                return &commands[index];
            }
        }

        return nullptr;
    }

    Result<void> Fill() noexcept {
        const Guid state = *plan_.spot.node;
        const nodegraph::Graph* const inside =
            nodegraph::FindOwnedGraph(context_.view.Document(), state, StateGraphRole);
        const Name output = catalog_.FindName(AnimationOutputNodeKey);
        for (usize index = 0; inside != nullptr && index < inside->nodes.Size(); ++index) {
            const nodegraph::GraphNode& node = inside->nodes[index];
            if (node.type != output) {
                continue;
            }

            const nodegraph::NodeLayout* const placed =
                nodegraph::FindNodeLayout(context_.layout, inside->id, node.id);
            auto filled = FillGraph(inside->id, node.id,
                                    placed != nullptr ? placed->position : Vec2(), assets_[0]);
            return filled ? result_.nodes.TryPushBack(state) : Move(filled);
        }

        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // graph의 결과 output에 asset을 재생하는 노드를 잇는다. graph는 아직 문서에 없을 수 있다.
    Result<void> FillGraph(Guid graph, Guid output, Vec2 at,
                           const AnimationDroppedAsset& asset) noexcept {
        auto properties = MakeProperties(asset);
        if (!properties) {
            return Result<void>::Failure(properties.Error());
        }

        const bool isAimOffset = asset.kind == Kind::MeshAdditiveBlend;
        const Vec2 play(at.x - StateNodeDistance * (isAimOffset ? 2.0f : 1.0f), at.y);
        auto source = AddByKey(graph, NodeKeyOf(asset.kind), Move(properties.Value()), play);
        if (!source) {
            return Result<void>::Failure(source.Error());
        }

        MadeNode last = source.Value();
        if (isAimOffset) {
            auto apply = AddByKey(graph, AnimationApplyAdditiveNodeKey, Array<uint8>(allocator_),
                                  Vec2(at.x - StateNodeDistance, at.y));
            auto joined =
                apply ? Join(graph, last, apply.Value().node, AnimationApplyAdditiveNodeKey, 1)
                      : Result<void>::Failure(apply.Error());
            if (!joined) {
                return joined;
            }

            last = apply.Value();
        }

        return Join(graph, last, output, AnimationOutputNodeKey, 0);
    }

    // toKey인 노드의 poseInput번째 pose 입력에 잇는다.
    Result<void> Join(Guid graph, const MadeNode& from, Guid to, StringView toKey,
                      uint32 poseInput) noexcept {
        const AnimationNodeType* const type = catalog_.Find(catalog_.FindName(toKey));
        uint32 seen = 0;
        for (usize index = 0; type != nullptr && index < type->pins.Size(); ++index) {
            const AnimationNodePin& pin = type->pins[index];
            if (!pin.input || pin.type != AnimationPinType::Pose || seen++ != poseInput) {
                continue;
            }

            auto key = names_.TryIntern(pin.key);
            if (!key) {
                return Result<void>::Failure(key.Error());
            }

            nodegraph::GraphEdge edge;
            edge.fromNode = from.node;
            edge.fromPin = from.output;
            edge.toNode = to;
            edge.toPin = key.Value();
            return out_.Connect(graph, edge);
        }

        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // ---- 노드 하나 ----

    // asset을 재생하는 노드의 속성이다.
    Properties MakeProperties(const AnimationDroppedAsset& asset) noexcept {
        const Name name = catalog_.FindName(NodeKeyOf(asset.kind));
        const AnimationNodeType* const type = catalog_.Find(name);
        if (type == nullptr) {
            return Properties::Failure(ErrorCode::NotFound);
        }

        nodegraph::NodePropertyWriter writer(allocator_, type->properties());
        auto written = writer.WriteGuid(NodeFieldOf(asset.kind), asset.asset.value);
        if (written && asset.kind != Kind::Graph) {
            written = writer.WriteBool(LoopField, asset.loop);
        } else if (written) {
            written = PrepareCallNames();
            written = written ? WriteName(asset.name, AnimationCallDefaultName, callNames_, writer)
                              : Move(written);
        }

        auto bytes = written ? writer.Finish() : Properties::Failure(written.Error());
        if (!bytes || asset.kind != Kind::Graph) {
            return bytes;
        }

        nodegraph::GraphNode node(allocator_);
        node.type = name;
        node.typeSchemaVersion = type->version;
        node.properties.bytes = Move(bytes.Value());
        Array<uint8> fitted(allocator_);
        auto synced =
            SyncAnimationCallPins(node, catalog_, *asset.signature, names_, allocator_, fitted);
        return synced ? Properties::Success(Move(fitted)) : Properties::Failure(synced.Error());
    }

    Result<void> PrepareCallNames() noexcept {
        if (hasCallNames_) {
            return Result<void>::Success();
        }

        hasCallNames_ = true;
        return CollectAnimationNodeNames(context_.view.Document(), AnimationNodeKind::CallGraph,
                                         catalog_, allocator_, callNames_);
    }

    // 쓸 수 있는 이름이면 wanted, 아니면 fallback에서 겹치지 않는 이름을 만들어 적는다.
    Result<void> WriteName(StringView wanted, StringView fallback, Array<String>& used,
                           nodegraph::NodePropertyWriter& writer) noexcept {
        constexpr bool IsInPath = true;
        const StringView trimmed = wanted.TrimAscii();
        const bool isValid =
            !trimmed.IsEmpty() && CheckAnimationNameText(trimmed, IsInPath).IsValid();
        StringBuilder<> name(allocator_);
        if (auto made =
                nodegraph::MakeUniqueNodeName(used.View(), isValid ? trimmed : fallback, name);
            !made) {
            return made;
        }

        String kept(allocator_);
        auto noted = kept.TryAppend(name.View());
        noted = noted ? used.TryPushBack(Move(kept)) : Move(noted);
        return noted ? writer.WriteText(AnimationNodeNameField, name.View()) : Move(noted);
    }

    // properties가 비었으면 기본 속성이다.
    Result<MadeNode> AddByKey(Guid graph, StringView key, Array<uint8>&& properties,
                              Vec2 position) noexcept {
        using Made = Result<MadeNode>;
        const Name name = catalog_.FindName(key);
        const AnimationNodeType* const type = catalog_.Find(name);
        if (type == nullptr) {
            return Made::Failure(ErrorCode::NotFound);
        }

        if (properties.IsEmpty() && type->properties != nullptr) {
            auto bytes = nodegraph::NodePropertyWriter(allocator_, type->properties()).Finish();
            if (!bytes) {
                return Made::Failure(bytes.Error());
            }

            properties = Move(bytes.Value());
        }

        MadeNode made;
        for (const AnimationNodePin& pin : type->pins) {
            if (!pin.input && pin.type == AnimationPinType::Pose) {
                auto output = names_.TryIntern(pin.key);
                if (!output) {
                    return Made::Failure(output.Error());
                }

                made.output = output.Value();
                break;
            }
        }

        auto added = AddNode(graph, name, *type, Move(properties), position);
        if (!added) {
            return Made::Failure(added.Error());
        }

        made.node = added.Value();
        return Made::Success(made);
    }

    Result<Guid> AddNode(Guid graph, Name name, const AnimationNodeType& type,
                         Array<uint8>&& properties, Vec2 position) noexcept {
        auto id = ids_.Next();
        if (!id) {
            return id;
        }

        nodegraph::GraphNode node(allocator_);
        node.id = id.Value();
        node.type = name;
        node.typeSchemaVersion = type.version;
        node.properties.bytes = Move(properties);
        nodegraph::NodeLayout layout(allocator_);
        layout.node = node.id;
        layout.position = position;
        auto added = out_.AddNode(graph, node, layout);
        return added ? Move(id) : Result<Guid>::Failure(added.Error());
    }

    static constexpr StringView AnimationStateDefaultName = "State";
    static constexpr StringView AnimationCallDefaultName = "Graph";

    const AnimationGraphAssetContext& context_;
    const AnimationGraphCatalog& catalog_;
    NamePool& names_;
    Allocator& allocator_;
    const AnimationAssetDropPlan& plan_;
    Span<const AnimationDroppedAsset> assets_;
    nodegraph::GraphIdSource& ids_;
    nodegraph::GraphCommandList& out_;
    AnimationAssetDropResult& result_;
    // 문서에 있는 이름과 앞에서 만든 이름이다.
    Array<String> stateNames_;
    Array<String> callNames_;
    bool hasCallNames_ = false;
};

} // namespace animation_graph_asset_edits

Result<AnimationAssetDropPlan>
PlanAnimationAssetDrop(const AnimationGraphAssetContext& context,
                       const AnimationAssetDropSpot& spot,
                       Span<const AnimationDroppedAsset> assets) noexcept {
    return animation_graph_asset_edits::DropPlanner(context, spot, assets).Plan();
}

Result<void> BuildAnimationAssetDrop(const AnimationGraphAssetContext& context,
                                     const AnimationAssetDropPlan& plan,
                                     Span<const AnimationDroppedAsset> assets,
                                     nodegraph::GraphIdSource& ids,
                                     nodegraph::GraphCommandList& out,
                                     AnimationAssetDropResult& result) noexcept {
    return animation_graph_asset_edits::DropBuilder(context, plan, assets, ids, out, result)
        .Build();
}

} // namespace rocks
