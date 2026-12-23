#include "SoundGraphMemberNames.h"

#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <NodeGraph/GraphNameOrder.h>
#include <SoundGraphTools/SoundGraphMembers.h>

// SoundGraph 멤버 목록이다(Docs/Design/AudioSystem 3.60a.7절).
namespace rocks::soundgraph {

namespace {

// 이름이 있는 노드 하나다. 문서를 빌린다.
struct FoundNode {
    const nodegraph::Graph* graph = nullptr;
    const nodegraph::GraphNode* node = nullptr;
    const SoundDocumentNodeType* type = nullptr;
    StringView name;
    // 문서 안 순서다.
    uint32 order = 0;
};

SoundGraphMemberKind KindOf(SoundDocumentRole role) noexcept {
    return role == SoundDocumentRole::Input         ? SoundGraphMemberKind::Input
           : role == SoundDocumentRole::ValueOutput ? SoundGraphMemberKind::Output
                                                    : SoundGraphMemberKind::Variable;
}

int32 CompareBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return left.Size() < right.Size() ? -1 : 1;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return left[index] < right[index] ? -1 : 1;
        }
    }

    return 0;
}

// 한 멤버의 노드가 이어지도록 하는 순서다. 0이면 한 멤버다(IsSameSoundMember와 같다 — 값 출력은
// 노드마다 다르다).
int32 CompareMember(const FoundNode& left, const FoundNode& right) noexcept {
    const SoundGraphMemberKind leftKind = KindOf(left.type->role);
    const SoundGraphMemberKind rightKind = KindOf(right.type->role);
    if (leftKind != rightKind) {
        return leftKind < rightKind ? -1 : 1;
    }

    if (const int32 names = nodegraph::CompareNameText(left.name, right.name); names != 0) {
        return names;
    }

    if (left.type->valueType != right.type->valueType) {
        return left.type->valueType < right.type->valueType ? -1 : 1;
    }

    if (leftKind == SoundGraphMemberKind::Output) {
        return left.order == right.order ? 0 : left.order < right.order ? -1 : 1;
    }

    if (const int32 bytes =
            CompareBytes(left.node->properties.bytes.View(), right.node->properties.bytes.View());
        bytes != 0 || leftKind == SoundGraphMemberKind::Variable) {
        return bytes;
    }

    // 입력은 버전과 상태까지 같아야 컴파일러가 합친다.
    if (left.node->typeSchemaVersion != right.node->typeSchemaVersion) {
        return left.node->typeSchemaVersion < right.node->typeSchemaVersion ? -1 : 1;
    }

    return left.node->enableState == right.node->enableState  ? 0
           : left.node->enableState < right.node->enableState ? -1
                                                              : 1;
}

bool IsConnected(const nodegraph::Graph& graph, Guid node) noexcept {
    for (const nodegraph::GraphEdge& edge : graph.edges) {
        if (edge.fromNode == node || edge.toNode == node) {
            return true;
        }
    }

    return false;
}

Result<void> FindNodes(const nodegraph::GraphDocument& document, const SoundGraphCatalog& catalog,
                       Allocator& allocator, Array<FoundNode>& out) noexcept {
    uint32 order = 0;
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            ++order;
            const SoundDocumentNodeType* type = catalog.Find(node.type);
            if (type == nullptr || SoundNameScopeOf(type->role) == SoundNameScope::None) {
                continue;
            }

            auto name = ReadSoundMemberName(node, *type, allocator);
            if (!name) {
                if (name.Error() == ErrorCode::OutOfMemory) {
                    return Result<void>::Failure(name.Error());
                }

                continue;
            }

            if (auto pushed = out.TryPushBack(FoundNode{&graph, &node, type, name.Value(), order});
                !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> CollectSoundGraphMembers(const nodegraph::GraphDocument& document,
                                      const SoundGraphCatalog& catalog, Allocator& allocator,
                                      SoundGraphMemberList& out) noexcept {
    out.members.Clear();
    out.nodes.Clear();
    Array<FoundNode> found(allocator);
    if (auto collected = FindNodes(document, catalog, allocator, found); !collected) {
        return collected;
    }

    algo::Sort(found.View(), [](const FoundNode& left, const FoundNode& right) noexcept {
        const int32 order = CompareMember(left, right);
        return order != 0 ? order < 0 : left.order < right.order;
    });

    SoundGraphMemberList built(allocator);
    for (usize index = 0; index < found.Size(); ++index) {
        const FoundNode& node = found[index];
        if (index == 0 || CompareMember(found[index - 1], node) != 0) {
            SoundGraphMember member(allocator);
            member.kind = KindOf(node.type->role);
            member.type = node.type->valueType;
            member.firstNode = static_cast<uint32>(index);
            if (auto named = member.name.TryAssign(node.name); !named) {
                return named;
            }

            if (auto pushed = built.members.TryPushBack(Move(member)); !pushed) {
                return pushed;
            }
        }

        ++built.members[built.members.Size() - 1].nodeCount;
        const SoundGraphMemberNode entry{node.graph->id, node.node->id, node.type->role,
                                         IsConnected(*node.graph, node.node->id)};
        if (auto pushed = built.nodes.TryPushBack(entry); !pushed) {
            return pushed;
        }
    }

    // 보이는 순서는 종류, 이름, 첫 노드의 문서 순서다. nodes는 묶음이 이어져 있으면 되므로
    // 그대로다.
    algo::Sort(built.members.View(), [&found](const SoundGraphMember& left,
                                              const SoundGraphMember& right) noexcept {
        if (left.kind != right.kind) {
            return left.kind < right.kind;
        }

        const int32 names = nodegraph::CompareNameText(left.name.View(), right.name.View());
        return names != 0 ? names < 0 : found[left.firstNode].order < found[right.firstNode].order;
    });
    out = Move(built);
    return Result<void>::Success();
}

} // namespace rocks::soundgraph
