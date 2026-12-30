#include "AnimationNodeNames.h"

#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraphTools/AnimationStateAlias.h>
#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>

namespace rocks {

namespace animation_state_alias {

bool IsState(const AnimationGraphCatalog& catalog, const nodegraph::GraphNode& node) noexcept {
    const AnimationNodeType* const type = catalog.Find(node.type);
    return type != nullptr && IsAnimationState(type->kind);
}

bool HasState(Span<const Guid> states, Guid state) noexcept {
    for (const Guid& each : states) {
        if (each == state) {
            return true;
        }
    }

    return false;
}

// alias의 속성을 연다. 별칭이 아니면 InvalidArgument다.
Result<nodegraph::NodePropertyReader> OpenAlias(const AnimationGraphCatalog& catalog,
                                                const nodegraph::GraphNode& alias,
                                                Allocator& allocator) noexcept {
    const AnimationNodeType* const type = catalog.Find(alias.type);
    if (type == nullptr || type->kind != AnimationNodeKind::StateAlias) {
        return Result<nodegraph::NodePropertyReader>::Failure(ErrorCode::InvalidArgument);
    }

    return OpenAnimationNodeProperties(*type, alias.properties.bytes.View(), allocator);
}

// 별칭에 적힌 것 가운데 machine에 있는 상태와 분기점을 적힌 차례대로 out 끝에 더한다. 되풀이한 것은
// 뺀다.
Result<void> ReadStates(const nodegraph::GraphReadView& view, const AnimationGraphCatalog& catalog,
                        const nodegraph::Graph& machine, nodegraph::NodePropertyReader& reader,
                        Array<Guid>& out) noexcept {
    Array<Guid> states(out.GetAllocator());
    if (auto read = reader.ReadGuidArray(AnimationAliasStatesField, states); !read) {
        return read;
    }

    const usize first = out.Size();
    for (const Guid& state : states) {
        const nodegraph::GraphNode* const node = view.FindNode(machine, state);
        if (node == nullptr || !IsState(catalog, *node) ||
            HasState(out.View().RightChop(first), state)) {
            continue;
        }

        if (auto added = out.TryPushBack(state); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool ChoiceLess(const AnimationAliasChoice& left, const AnimationAliasChoice& right) noexcept {
    const int32 order = nodegraph::CompareNameText(left.name.View(), right.name.View());
    return order != 0 ? order < 0 : nodegraph::CompareGuid(left.state, right.state) < 0;
}

} // namespace animation_state_alias

Result<void> CollectAliasedAnimationStates(const nodegraph::GraphReadView& view,
                                           const AnimationGraphCatalog& catalog, Guid graph,
                                           const nodegraph::GraphNode& alias,
                                           Array<Guid>& out) noexcept {
    using namespace animation_state_alias;
    const nodegraph::Graph* const machine = view.FindGraph(graph);
    if (machine == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto reader = OpenAlias(catalog, alias, out.GetAllocator());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    const auto allStates = reader.Value().ReadBool(AnimationAliasAllStatesField, false);
    if (!allStates) {
        return Result<void>::Failure(allStates.Error());
    }

    if (!allStates.Value()) {
        return ReadStates(view, catalog, *machine, reader.Value(), out);
    }

    for (const nodegraph::GraphNode& node : machine->nodes) {
        if (!IsState(catalog, node)) {
            continue;
        }

        if (auto added = out.TryPushBack(node.id); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> CollectAnimationAliasChoices(const nodegraph::GraphReadView& view,
                                          const AnimationGraphCatalog& catalog, Guid graph,
                                          const nodegraph::GraphNode& alias,
                                          Array<AnimationAliasChoice>& out) noexcept {
    using namespace animation_state_alias;
    const nodegraph::Graph* const machine = view.FindGraph(graph);
    if (machine == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = out.GetAllocator();
    auto reader = OpenAlias(catalog, alias, allocator);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    Array<Guid> chosen(allocator);
    if (auto read = ReadStates(view, catalog, *machine, reader.Value(), chosen); !read) {
        return read;
    }

    const usize first = out.Size();
    nodegraph::GraphNodeTitle title(allocator);
    for (const nodegraph::GraphNode& node : machine->nodes) {
        const AnimationNodeType* const type = catalog.Find(node.type);
        const bool isChosen = HasState(chosen.View(), node.id);
        if (!isChosen && (type == nullptr || type->kind != AnimationNodeKind::State)) {
            continue;
        }

        AnimationAliasChoice choice(allocator);
        choice.state = node.id;
        choice.isChosen = isChosen;
        auto added = nodegraph::ReadGraphNodeTitle(view, node, allocator, title);
        added = added ? choice.name.TryAssign(title.name.View()) : Move(added);
        added = added ? out.TryPushBack(Move(choice)) : Move(added);
        if (!added) {
            return added;
        }
    }

    algo::Sort(out.View().RightChop(first), &ChoiceLess);
    return Result<void>::Success();
}

Result<void> BuildAnimationAliasStates(const nodegraph::GraphReadView& view,
                                       const AnimationGraphCatalog& catalog, Guid graph, Guid alias,
                                       Span<const Guid> states, bool isChosen, Allocator& allocator,
                                       nodegraph::GraphCommandList& out) noexcept {
    using namespace animation_state_alias;
    const nodegraph::Graph* const machine = view.FindGraph(graph);
    const nodegraph::GraphNode* const node =
        machine != nullptr ? view.FindNode(*machine, alias) : nullptr;
    if (node == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto reader = OpenAlias(catalog, *node, allocator);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    Array<Guid> before(allocator);
    if (auto read = ReadStates(view, catalog, *machine, reader.Value(), before); !read) {
        return read;
    }

    // 남는 것은 앞의 차례를 지키고 새것은 뒤에 붙는다.
    Array<Guid> after(allocator);
    for (const Guid& state : before) {
        if (!isChosen && HasState(states, state)) {
            continue;
        }

        if (auto added = after.TryPushBack(state); !added) {
            return added;
        }
    }

    for (usize index = 0; isChosen && index < states.Size(); ++index) {
        const Guid& state = states[index];
        const nodegraph::GraphNode* const found = view.FindNode(*machine, state);
        if (found == nullptr || !IsState(catalog, *found) || HasState(after.View(), state)) {
            continue;
        }

        if (auto added = after.TryPushBack(state); !added) {
            return added;
        }
    }

    // 더하기만 하거나 빼기만 하므로 수가 같으면 바뀐 것이 없다.
    if (after.Size() == before.Size()) {
        return Result<void>::Success();
    }

    nodegraph::NodePropertyWriter writer(allocator, catalog.Find(node->type)->properties());
    const StringView changed[] = {AnimationAliasStatesField};
    auto written = writer.CopyFieldsExcept(reader.Value(), changed);
    written =
        written ? writer.WriteGuidArray(AnimationAliasStatesField, after.View()) : Move(written);
    if (!written) {
        return written;
    }

    auto bytes = writer.Finish();
    return bytes ? out.SetNodeProperties(graph, alias, bytes.Value().View())
                 : Result<void>::Failure(bytes.Error());
}

} // namespace rocks
