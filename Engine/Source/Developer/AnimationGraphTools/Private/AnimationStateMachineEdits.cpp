#include "AnimationNodeNames.h"

#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraphTools/AnimationStateMachineEdits.h>
#include <Core/Math/Vector2.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraph/UniqueNodeName.h>
#include <NodeGraphTools/GraphActions.h>
#include <NodeGraphTools/GraphLinkEnds.h>

namespace rocks {

namespace animation_state_machine_edits {

constexpr StringView SelfAliasName = "Self";
constexpr StringView MinReentryField = "minTimeBeforeReentry";
// 상태에서 별칭까지의 거리다(UE 5.8 CreateSelfTransition과 같은 자리다).
constexpr Vec2 SelfAliasOffset{200.0f, -100.0f};

// 노드 종류의 상태 핀이다. 없으면 빈 이름이다.
Result<Name> FindStatePin(const AnimationNodeType& type, bool isInput, NamePool& names) noexcept {
    for (const AnimationNodePin& pin : type.pins) {
        if (pin.input == isInput && pin.type == AnimationPinType::State) {
            return names.TryIntern(pin.key);
        }
    }

    return Result<Name>::Success(Name());
}

// 상태마다 별칭과 전이를 더한다.
class SelfTransitionBuilder {
public:
    SelfTransitionBuilder(const nodegraph::GraphReadView& view,
                          const AnimationGraphCatalog& catalog, const nodegraph::Graph& graph,
                          nodegraph::GraphIdSource& ids, Allocator& allocator,
                          nodegraph::GraphCommandList& out) noexcept
        : view_(view), graph_(graph), ids_(ids), allocator_(allocator), out_(out),
          aliasName_(catalog.FindName(AnimationStateAliasNodeKey)),
          transitionName_(catalog.FindName(AnimationStateTransitionNodeKey)),
          alias_(catalog.Find(aliasName_)), transition_(catalog.Find(transitionName_)),
          names_(allocator) {
    }

    Result<void> Open(const AnimationGraphCatalog& catalog) noexcept {
        if (alias_ == nullptr || transition_ == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        return CollectAnimationNodeNamesIn(graph_, AnimationNodeKind::StateAlias, catalog,
                                           allocator_, names_);
    }

    Result<void> Add(Guid state, Name stateIn, Vec2 position) noexcept {
        const Vec2 aliasPosition(position.x + SelfAliasOffset.x, position.y + SelfAliasOffset.y);
        auto alias = AddAlias(state, aliasPosition);
        if (!alias) {
            return Result<void>::Failure(alias.Error());
        }

        // 화면은 전이를 두 끝의 사이에 그린다. 적는 자리는 두 자리의 가운데다.
        auto transition = AddTransition(
            Vec2((position.x + aliasPosition.x) * 0.5f, (position.y + aliasPosition.y) * 0.5f));
        if (!transition) {
            return Result<void>::Failure(transition.Error());
        }

        if (auto owned = nodegraph::AppendOwnedGraphs(view_, transitionName_, transition.Value(),
                                                      ids_, out_);
            !owned) {
            return owned;
        }

        NamePool& names = view_.Registry().Names();
        auto aliasOut = FindStatePin(*alias_, false, names);
        auto from = names.TryIntern(AnimationTransitionFromPin);
        auto to = names.TryIntern(AnimationTransitionToPin);
        if (!aliasOut || !from || !to) {
            return Result<void>::Failure(!aliasOut ? aliasOut.Error()
                                         : !from   ? from.Error()
                                                   : to.Error());
        }

        nodegraph::GraphEdge source;
        source.fromNode = alias.Value();
        source.fromPin = aliasOut.Value();
        source.toNode = transition.Value();
        source.toPin = from.Value();
        if (auto connected = out_.Connect(graph_.id, source); !connected) {
            return connected;
        }

        nodegraph::GraphEdge target;
        target.fromNode = transition.Value();
        target.fromPin = to.Value();
        target.toNode = state;
        target.toPin = stateIn;
        return out_.Connect(graph_.id, target);
    }

private:
    Result<Guid> AddAlias(Guid state, Vec2 position) noexcept {
        StringBuilder<> name(allocator_);
        if (auto made = nodegraph::MakeUniqueNodeName(names_.View(), SelfAliasName, name); !made) {
            return Result<Guid>::Failure(made.Error());
        }

        String used(allocator_);
        if (auto kept = used.TryAppend(name.View()); !kept) {
            return Result<Guid>::Failure(kept.Error());
        }

        if (auto kept = names_.TryPushBack(Move(used)); !kept) {
            return Result<Guid>::Failure(kept.Error());
        }

        nodegraph::NodePropertyWriter writer(allocator_, alias_->properties());
        if (auto written = writer.WriteText(AnimationNodeNameField, name.View()); !written) {
            return Result<Guid>::Failure(written.Error());
        }

        if (auto written = writer.WriteGuidArray(AnimationAliasStatesField, {&state, 1});
            !written) {
            return Result<Guid>::Failure(written.Error());
        }

        return AddNode(aliasName_, *alias_, writer, position);
    }

    Result<Guid> AddTransition(Vec2 position) noexcept {
        nodegraph::NodePropertyWriter writer(allocator_, transition_->properties());
        if (auto written = writer.WriteBool(AnimationTransitionAllowSelfField, true); !written) {
            return Result<Guid>::Failure(written.Error());
        }

        // 기본값은 시간을 보지 않으므로 조건이 참인 동안 프레임마다 다시 들어간다.
        if (auto written = writer.WriteFloat(MinReentryField, 0.0f); !written) {
            return Result<Guid>::Failure(written.Error());
        }

        return AddNode(transitionName_, *transition_, writer, position);
    }

    Result<Guid> AddNode(Name name, const AnimationNodeType& type,
                         const nodegraph::NodePropertyWriter& writer, Vec2 position) noexcept {
        auto properties = writer.Finish();
        if (!properties) {
            return Result<Guid>::Failure(properties.Error());
        }

        auto id = ids_.Next();
        if (!id) {
            return id;
        }

        nodegraph::GraphNode node(allocator_);
        node.id = id.Value();
        node.type = name;
        node.typeSchemaVersion = type.version;
        node.properties.bytes = Move(properties.Value());
        nodegraph::NodeLayout layout(allocator_);
        layout.node = node.id;
        layout.position = position;
        if (auto added = out_.AddNode(graph_.id, node, layout); !added) {
            return Result<Guid>::Failure(added.Error());
        }

        return id;
    }

    const nodegraph::GraphReadView& view_;
    const nodegraph::Graph& graph_;
    nodegraph::GraphIdSource& ids_;
    Allocator& allocator_;
    nodegraph::GraphCommandList& out_;
    Name aliasName_;
    Name transitionName_;
    const AnimationNodeType* alias_ = nullptr;
    const AnimationNodeType* transition_ = nullptr;
    // 그래프에 있는 이름과 앞에서 만든 이름이다.
    Array<String> names_;
};

} // namespace animation_state_machine_edits

Result<void> BuildAnimationSelfTransitions(const nodegraph::GraphReadView& view,
                                           const nodegraph::GraphDocumentLayout& layout,
                                           const AnimationGraphCatalog& catalog, Guid graph,
                                           Span<const Guid> states, nodegraph::GraphIdSource& ids,
                                           Allocator& allocator,
                                           nodegraph::GraphCommandList& out) noexcept {
    using namespace animation_state_machine_edits;
    const nodegraph::Graph* found = view.FindGraph(graph);
    if (found == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SelfTransitionBuilder builder(view, catalog, *found, ids, allocator, out);
    if (auto opened = builder.Open(catalog); !opened) {
        return opened;
    }

    for (const Guid& state : states) {
        const nodegraph::GraphNode* node = view.FindNode(*found, state);
        const AnimationNodeType* type = node != nullptr ? catalog.Find(node->type) : nullptr;
        if (type == nullptr || type->kind != AnimationNodeKind::State) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto stateIn = FindStatePin(*type, true, view.Registry().Names());
        if (!stateIn) {
            return Result<void>::Failure(stateIn.Error());
        }

        const nodegraph::NodeLayout* placed = nodegraph::FindNodeLayout(layout, graph, state);
        if (auto added =
                builder.Add(state, stateIn.Value(), placed != nullptr ? placed->position : Vec2());
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> BuildAnimationTransitionReverse(const nodegraph::GraphReadView& view,
                                             const AnimationGraphCatalog& catalog, Guid graph,
                                             Span<const Guid> transitions, Allocator& allocator,
                                             nodegraph::GraphCommandList& out) noexcept {
    using namespace animation_state_machine_edits;
    const nodegraph::Graph* found = view.FindGraph(graph);
    if (found == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto typeOf = [&](Guid id) noexcept {
        const nodegraph::GraphNode* node = view.FindNode(*found, id);
        return node != nullptr ? catalog.Find(node->type) : nullptr;
    };
    for (const Guid& transition : transitions) {
        nodegraph::GraphLinkEnds ends;
        auto isLink = nodegraph::FindGraphLinkEnds(view, graph, transition, allocator, ends);
        if (!isLink) {
            return Result<void>::Failure(isLink.Error());
        }

        const AnimationNodeType* type = isLink.Value() ? typeOf(transition) : nullptr;
        const AnimationNodeType* oldSource = typeOf(ends.source.fromNode);
        const AnimationNodeType* oldTarget = typeOf(ends.target.toNode);
        if (type == nullptr || type->kind != AnimationNodeKind::StateTransition ||
            oldSource == nullptr || oldTarget == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        NamePool& names = view.Registry().Names();
        auto newOut = FindStatePin(*oldTarget, false, names);
        auto newIn = FindStatePin(*oldSource, true, names);
        if (!newOut || !newIn) {
            return Result<void>::Failure(!newOut ? newOut.Error() : newIn.Error());
        }

        if (newOut.Value().IsNone() || newIn.Value().IsNone()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (ends.source.fromNode == ends.target.toNode) {
            continue;
        }

        // 전이의 핀은 간선을 하나만 가지므로 새 간선이 옛 간선을 바꾼다.
        nodegraph::GraphEdge source = ends.source;
        source.fromNode = ends.target.toNode;
        source.fromPin = newOut.Value();
        source.order = 0;
        if (auto connected = out.Connect(graph, source); !connected) {
            return connected;
        }

        nodegraph::GraphEdge target = ends.target;
        target.toNode = ends.source.fromNode;
        target.toPin = newIn.Value();
        target.order = 0;
        if (auto connected = out.Connect(graph, target); !connected) {
            return connected;
        }
    }

    return Result<void>::Success();
}

Result<void> BuildAnimationTransitionDisabled(const nodegraph::GraphReadView& view,
                                              const AnimationGraphCatalog& catalog, Guid graph,
                                              Span<const Guid> transitions, bool isDisabled,
                                              Allocator& allocator,
                                              nodegraph::GraphCommandList& out) noexcept {
    const nodegraph::Graph* found = view.FindGraph(graph);
    if (found == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const Guid& transition : transitions) {
        const nodegraph::GraphNode* node = view.FindNode(*found, transition);
        const AnimationNodeType* type = node != nullptr ? catalog.Find(node->type) : nullptr;
        if (type == nullptr || type->kind != AnimationNodeKind::StateTransition) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto reader = OpenAnimationNodeProperties(*type, node->properties.bytes.View(), allocator);
        if (!reader) {
            return Result<void>::Failure(reader.Error());
        }

        auto disabled = reader.Value().ReadBool(AnimationTransitionDisabledField, false);
        if (!disabled) {
            return Result<void>::Failure(disabled.Error());
        }

        if (disabled.Value() == isDisabled) {
            continue;
        }

        nodegraph::NodePropertyWriter writer(allocator, type->properties());
        const StringView changed[] = {AnimationTransitionDisabledField};
        if (auto copied = writer.CopyFieldsExcept(reader.Value(), changed); !copied) {
            return copied;
        }

        if (auto written = writer.WriteBool(AnimationTransitionDisabledField, isDisabled);
            !written) {
            return written;
        }

        auto bytes = writer.Finish();
        if (!bytes) {
            return Result<void>::Failure(bytes.Error());
        }

        if (auto set = out.SetNodeProperties(graph, transition, bytes.Value().View()); !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
