#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphMembersModel.h"

#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <GraphView/GraphDisplayName.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/GraphNodeName.h>

namespace rocks::editor {

namespace animation_graph_members_model {

bool IsSameMember(const AnimationGraphMember& left, const AnimationGraphMember& right) noexcept {
    return left.key == right.key && left.parent == right.parent && left.kind == right.kind &&
           left.canRename == right.canRename && left.graph == right.graph &&
           left.place.graph == right.place.graph && left.place.node == right.place.node &&
           left.index == right.index && left.type == right.type &&
           left.name.View() == right.name.View() && left.tooltip.IsIdentical(right.tooltip);
}

// 앞 목록에 있던 id면 그 키, 아니면 새 키다.
uint64 TakeKey(const HashMap<Guid, uint64>& known, Guid id, uint64& next) noexcept {
    const uint64* const key = known.Find(id);
    return key != nullptr ? *key : next++;
}

// 그래프의 줄에 보일 이름과 고칠 수 있는지를 채운다.
Result<void> ReadGraphName(const AnimationGraphMembersSource& source,
                           const AnimationGraphMemberGraph& graph, Allocator& allocator,
                           AnimationGraphMember& out) noexcept {
    if (graph.parent == AnimationGraphMemberGraph::NoParent) {
        return out.name.TryAssign(source.assetName);
    }

    const nodegraph::Graph* const parent = source.view.FindGraph(out.place.graph);
    const nodegraph::GraphNode* const owner =
        parent != nullptr ? source.view.FindNode(*parent, graph.owner) : nullptr;
    if (owner != nullptr) {
        auto named = nodegraph::ReadGraphNodeName(source.view, *owner, allocator, out.name);
        if (!named) {
            return Result<void>::Failure(named.Error());
        }

        // 이름이 비었으면 이동 줄처럼 주인의 제목을 보인다.
        out.canRename = named.Value();
        if (!out.name.IsEmpty()) {
            return Result<void>::Success();
        }
    }

    const nodegraph::Graph* const shown = source.view.FindGraph(graph.graph);
    return shown != nullptr ? ReadGraphDisplayName(source.view, source.layout, *shown,
                                                   source.presenter, allocator, out.name)
                            : Result<void>::Success();
}

// 형제 그래프의 차례다. 한 노드가 가진 그래프는 이어지고, 그 첫 그래프의 이름으로 견준다.
struct GraphOrder {
    Span<const AnimationGraphMember> members;
    Span<const AnimationGraphMemberGraph> graphs;
    // 같은 노드가 가진 첫 그래프의 번호다.
    Span<const uint32> leads;

    bool operator()(uint32 left, uint32 right) const noexcept {
        const uint32 leftParent = graphs[left].parent + 1;
        const uint32 rightParent = graphs[right].parent + 1;
        if (leftParent != rightParent) {
            return leftParent < rightParent;
        }

        const uint32 leftLead = leads[left];
        const uint32 rightLead = leads[right];
        if (leftLead == rightLead) {
            return left < right;
        }

        const int32 names = nodegraph::CompareNameText(members[leftLead].name.View(),
                                                       members[rightLead].name.View());
        return names != 0
                   ? names < 0
                   : nodegraph::CompareGuid(graphs[leftLead].owner, graphs[rightLead].owner) < 0;
    }
};

} // namespace animation_graph_members_model

struct AnimationGraphMembersModel::Draft {
    explicit Draft(Allocator& allocator) noexcept
        : members(allocator), order(allocator), rows(allocator), graphKeys(allocator),
          nodeKeys(allocator), parameters(allocator), children(allocator), ranges(allocator) {
    }

    Array<AnimationGraphMember> members;
    Array<uint32> order;
    HashMap<uint64, uint32> rows;
    HashMap<Guid, uint64> graphKeys;
    HashMap<Guid, uint64> nodeKeys;
    Array<ParameterIdentity> parameters;
    Array<uint64> children;
    HashMap<uint64, Range> ranges;
};

AnimationGraphMembersModel::AnimationGraphMembersModel(Allocator& allocator) noexcept
    : allocator_(allocator), members_(allocator), order_(allocator), rows_(allocator),
      graphKeys_(allocator), nodeKeys_(allocator), parameters_(allocator), filter_(allocator),
      children_(allocator), ranges_(allocator) {
}

Result<void> AnimationGraphMembersModel::AddGraphs(const AnimationGraphMembersSource& source,
                                                   const AnimationGraphMemberList& list,
                                                   Draft& draft) noexcept {
    using namespace animation_graph_members_model;
    for (const AnimationGraphMemberGraph& graph : list.graphs) {
        AnimationGraphMember member(allocator_);
        member.kind = AnimationGraphMemberKind::Graph;
        member.key = TakeKey(graphKeys_, graph.graph, nextKey_);
        member.graph = graph.graph;
        member.parent = SectionKey(AnimationGraphMemberKind::Graph);
        if (graph.parent != AnimationGraphMemberGraph::NoParent) {
            // 부모는 늘 앞에 있다.
            member.parent = draft.members[graph.parent].key;
            member.place = {.graph = draft.members[graph.parent].graph, .node = graph.owner};
        }

        if (auto named = ReadGraphName(source, graph, allocator_, member); !named) {
            return named;
        }

        if (auto mapped = draft.graphKeys.InsertOrAssign(graph.graph, member.key); !mapped) {
            return Result<void>::Failure(mapped.Error());
        }

        if (auto added = draft.members.TryPushBack(Move(member)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

uint64 AnimationGraphMembersModel::TakeParameterKey(Span<const AnimationGraphParameter> parameters,
                                                    usize index, uint32 occurrence) noexcept {
    const Name name = parameters[index].name;
    const auto matches = [&](const ParameterIdentity& known) noexcept {
        return known.name == name && known.occurrence == occurrence;
    };
    // 차례가 그대로인 때가 많다.
    if (index < parameters_.Size() && matches(parameters_[index])) {
        return parameters_[index].key;
    }

    for (const ParameterIdentity& known : parameters_) {
        if (matches(known)) {
            return known.key;
        }
    }

    // 실행 취소처럼 밖에서 이름만 바뀌었다. 옛 이름이 남아 있으면 그 줄이 제 키를 갖는다.
    if (parameters.Size() == parameters_.Size()) {
        const Name before = parameters_[index].name;
        bool isGone = true;
        for (const AnimationGraphParameter& parameter : parameters) {
            isGone = isGone && !(parameter.name == before);
        }

        if (isGone) {
            return parameters_[index].key;
        }
    }

    return nextKey_++;
}

Result<void> AnimationGraphMembersModel::AddParameters(const AnimationGraphMemberContext& context,
                                                       Draft& draft) noexcept {
    HashMap<Name, uint32> counts(allocator_);
    for (usize index = 0; index < context.parameters.Size(); ++index) {
        const AnimationGraphParameter& parameter = context.parameters[index];
        AnimationGraphMember member(allocator_);
        member.kind = AnimationGraphMemberKind::Parameter;
        member.parent = SectionKey(AnimationGraphMemberKind::Parameter);
        member.index = static_cast<uint32>(index);
        member.type = parameter.type;
        member.tooltip = parameter.tooltip.Clone();
        const uint32* const seen = counts.Find(parameter.name);
        const uint32 occurrence = seen != nullptr ? *seen : 0;
        if (auto counted = counts.InsertOrAssign(parameter.name, occurrence + 1); !counted) {
            return Result<void>::Failure(counted.Error());
        }

        member.key = TakeParameterKey(context.parameters, index, occurrence);
        if (!parameter.name.IsNone()) {
            auto text = context.names.Acquire(parameter.name);
            if (!text) {
                return Result<void>::Failure(text.Error());
            }

            if (auto named = member.name.TryAssign(text.Value().View()); !named) {
                return named;
            }
        }

        member.canRename = true;
        if (auto known = draft.parameters.TryPushBack(ParameterIdentity{
                .name = parameter.name, .occurrence = occurrence, .key = member.key});
            !known) {
            return known;
        }

        if (auto added = draft.members.TryPushBack(Move(member)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphMembersModel::AddNodes(Span<const AnimationGraphNamedNode> nodes,
                                                  AnimationGraphMemberKind kind,
                                                  Draft& draft) noexcept {
    for (const AnimationGraphNamedNode& node : nodes) {
        AnimationGraphMember member(allocator_);
        member.kind = kind;
        member.parent = SectionKey(kind);
        member.key = animation_graph_members_model::TakeKey(nodeKeys_, node.place.node, nextKey_);
        member.place = node.place;
        member.canRename = true;
        if (auto named = member.name.TryAssign(node.name.View()); !named) {
            return named;
        }

        if (auto mapped = draft.nodeKeys.InsertOrAssign(node.place.node, member.key); !mapped) {
            return Result<void>::Failure(mapped.Error());
        }

        if (auto added = draft.members.TryPushBack(Move(member)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphMembersModel::Arrange(const AnimationGraphMemberList& list,
                                                 Draft& draft) noexcept {
    const usize count = draft.members.Size();
    const usize graphs = list.graphs.Size();
    Array<uint32> leads(draft.members.GetAllocator());
    for (usize index = 0; index < count; ++index) {
        if (auto added = draft.order.TryPushBack(static_cast<uint32>(index)); !added) {
            return added;
        }

        if (auto mapped =
                draft.rows.InsertOrAssign(draft.members[index].key, static_cast<uint32>(index));
            !mapped) {
            return Result<void>::Failure(mapped.Error());
        }

        if (index >= graphs) {
            continue;
        }

        // 한 노드가 가진 그래프는 목록에서 이어진다.
        const bool follows = index > 0 && list.graphs[index].owner != Guid{} &&
                             list.graphs[index].owner == list.graphs[index - 1].owner &&
                             list.graphs[index].parent == list.graphs[index - 1].parent;
        if (auto added = leads.TryPushBack(follows ? leads[index - 1] : static_cast<uint32>(index));
            !added) {
            return added;
        }
    }

    algo::Sort(Span<uint32>(draft.order.Data(), graphs),
               animation_graph_members_model::GraphOrder{.members = draft.members.View(),
                                                         .graphs = list.graphs.View(),
                                                         .leads = leads.View()});
    return Result<void>::Success();
}

Result<void> AnimationGraphMembersModel::Choose(Span<const AnimationGraphMember> members,
                                                Span<const uint32> order, StringView filter,
                                                Array<uint64>& children,
                                                HashMap<uint64, Range>& ranges) noexcept {
    HashMap<uint64, bool> ancestors(children.GetAllocator());
    Array<bool> shown(children.GetAllocator());
    if (auto sized = shown.TryResize(members.Size()); !sized) {
        return sized;
    }

    // 그래프는 부모가 앞이다. 뒤에서부터 보면 자식이 맞는지를 먼저 안다.
    for (usize left = members.Size(); left > 0; --left) {
        const AnimationGraphMember& member = members[left - 1];
        shown[left - 1] = filter.IsEmpty() || member.name.View().Contains(filter) ||
                          ancestors.Contains(member.key);
        if (!filter.IsEmpty() && shown[left - 1]) {
            if (auto marked = ancestors.InsertOrAssign(member.parent, true); !marked) {
                return Result<void>::Failure(marked.Error());
            }
        }
    }

    for (const uint32 row : order) {
        if (!shown[row]) {
            continue;
        }

        const AnimationGraphMember& member = members[row];
        Range range{.first = static_cast<uint32>(children.Size()), .count = 0};
        if (const Range* const known = ranges.Find(member.parent)) {
            range = *known;
        }

        ++range.count;
        if (auto counted = ranges.InsertOrAssign(member.parent, range); !counted) {
            return Result<void>::Failure(counted.Error());
        }

        if (auto added = children.TryPushBack(member.key); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool AnimationGraphMembersModel::IsSame(const Draft& draft) const noexcept {
    if (members_.Size() != draft.members.Size()) {
        return false;
    }

    for (usize index = 0; index < members_.Size(); ++index) {
        if (order_[index] != draft.order[index] ||
            !animation_graph_members_model::IsSameMember(members_[index], draft.members[index])) {
            return false;
        }
    }

    return true;
}

Result<bool>
AnimationGraphMembersModel::Rebuild(const AnimationGraphMembersSource& source) noexcept {
    using Rebuilt = Result<bool>;
    AnimationGraphMemberList list(allocator_);
    if (auto collected = CollectAnimationGraphMembers(source.context.document,
                                                      source.context.catalog, allocator_, list);
        !collected) {
        return Rebuilt::Failure(collected.Error());
    }

    Draft draft(allocator_);
    Result<void> made = AddGraphs(source, list, draft);
    if (made) {
        made = AddParameters(source.context, draft);
    }

    if (made) {
        made = AddNodes(list.inputPoses.View(), AnimationGraphMemberKind::InputPose, draft);
    }

    if (made) {
        made = AddNodes(list.layers.View(), AnimationGraphMemberKind::Layer, draft);
    }

    if (made) {
        made = Arrange(list, draft);
    }

    if (made) {
        made = Choose(draft.members.View(), draft.order.View(), filter_.View(), draft.children,
                      draft.ranges);
    }

    if (!made) {
        return Rebuilt::Failure(made.Error());
    }

    const bool changed = !IsSame(draft);
    members_ = Move(draft.members);
    order_ = Move(draft.order);
    rows_ = Move(draft.rows);
    graphKeys_ = Move(draft.graphKeys);
    nodeKeys_ = Move(draft.nodeKeys);
    parameters_ = Move(draft.parameters);
    children_ = Move(draft.children);
    ranges_ = Move(draft.ranges);
    return Rebuilt::Success(changed);
}

void AnimationGraphMembersModel::Clear() noexcept {
    members_.Clear();
    order_.Clear();
    rows_.Clear();
    graphKeys_.Clear();
    nodeKeys_.Clear();
    parameters_.Clear();
    children_.Clear();
    ranges_.Clear();
}

Result<void> AnimationGraphMembersModel::SetFilter(StringView text) noexcept {
    String filter(allocator_);
    if (auto copied = filter.TryAssign(text.TrimAscii()); !copied) {
        return copied;
    }

    Array<uint64> children(allocator_);
    HashMap<uint64, Range> ranges(allocator_);
    if (auto chosen = Choose(members_.View(), order_.View(), filter.View(), children, ranges);
        !chosen) {
        return chosen;
    }

    filter_ = Move(filter);
    children_ = Move(children);
    ranges_ = Move(ranges);
    return Result<void>::Success();
}

uint64 AnimationGraphMembersModel::SectionKey(AnimationGraphMemberKind kind) noexcept {
    return static_cast<uint64>(kind) + 1;
}

Optional<AnimationGraphMemberKind> AnimationGraphMembersModel::SectionOf(uint64 key) noexcept {
    if (key == NoAnimationGraphMemberKey || key > AnimationGraphMemberKindCount) {
        return {};
    }

    return static_cast<AnimationGraphMemberKind>(key - 1);
}

uint32 AnimationGraphMembersModel::ChildCount(uint64 parent) const noexcept {
    const Range* const range = ranges_.Find(parent);
    return range != nullptr ? range->count : 0;
}

uint64 AnimationGraphMembersModel::ChildKey(uint64 parent, uint32 index) const noexcept {
    const Range* const range = ranges_.Find(parent);
    return range != nullptr && index < range->count ? children_[range->first + index]
                                                    : NoAnimationGraphMemberKey;
}

const AnimationGraphMember* AnimationGraphMembersModel::Find(uint64 key) const noexcept {
    const uint32* const row = rows_.Find(key);
    return row != nullptr ? &members_[*row] : nullptr;
}

bool AnimationGraphMembersModel::IsShown(uint64 key) const noexcept {
    const AnimationGraphMember* const member = Find(key);
    for (uint32 index = 0; member != nullptr && index < ChildCount(member->parent); ++index) {
        if (ChildKey(member->parent, index) == key) {
            return true;
        }
    }

    return false;
}

uint64 AnimationGraphMembersModel::KeyOfGraph(Guid graph) const noexcept {
    const uint64* const key = graphKeys_.Find(graph);
    return key != nullptr ? *key : NoAnimationGraphMemberKey;
}

uint64 AnimationGraphMembersModel::KeyOfNode(Guid node) const noexcept {
    const uint64* const key = nodeKeys_.Find(node);
    return key != nullptr ? *key : NoAnimationGraphMemberKey;
}

uint64 AnimationGraphMembersModel::KeyOfParameter(usize index) const noexcept {
    return index < parameters_.Size() ? parameters_[index].key : NoAnimationGraphMemberKey;
}

uint64 AnimationGraphMembersModel::KeyBeside(uint64 key) const noexcept {
    const AnimationGraphMember* const member = Find(key);
    const uint32 count = member != nullptr ? ChildCount(member->parent) : 0;
    // 전이의 그래프 둘처럼 주인 노드가 같은 줄은 함께 사라진다.
    const auto goesTogether = [&](uint64 other) noexcept {
        const AnimationGraphMember* const sibling = Find(other);
        return other == key ||
               (member->kind == AnimationGraphMemberKind::Graph && sibling != nullptr &&
                sibling->kind == member->kind && sibling->place.node == member->place.node);
    };
    uint64 before = NoAnimationGraphMemberKey;
    bool isPast = false;
    for (uint32 index = 0; index < count; ++index) {
        const uint64 child = ChildKey(member->parent, index);
        isPast = isPast || child == key;
        if (goesTogether(child)) {
            continue;
        }

        if (isPast) {
            return child;
        }

        before = child;
    }

    return before;
}

void AnimationGraphMembersModel::FollowRename(uint64 key, Name to) noexcept {
    for (usize index = 0; index < parameters_.Size(); ++index) {
        if (parameters_[index].key == key) {
            parameters_[index].name = to;
        }
    }

    // 이름이 겹치던 줄은 번째가 바뀐다.
    for (usize index = 0; index < parameters_.Size(); ++index) {
        uint32 occurrence = 0;
        for (usize before = 0; before < index; ++before) {
            occurrence += parameters_[before].name == parameters_[index].name ? 1 : 0;
        }

        parameters_[index].occurrence = occurrence;
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
