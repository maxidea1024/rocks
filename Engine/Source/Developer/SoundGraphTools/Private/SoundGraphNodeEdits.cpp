#include "SoundGraphMemberNames.h"
#include "SoundValueRecord.h"

#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <SoundGraphTools/SoundGraphNodeEdits.h>

// 노드 속성 편집을 멤버 규칙에 맞추고 멤버의 타입을 바꾼다(Docs/Design/AudioSystem 3.60a.9절).
namespace rocks::soundgraph {

namespace {

SoundGraphMemberKind KindOf(SoundDocumentRole role) noexcept {
    return role == SoundDocumentRole::Input         ? SoundGraphMemberKind::Input
           : role == SoundDocumentRole::ValueOutput ? SoundGraphMemberKind::Output
                                                    : SoundGraphMemberKind::Variable;
}

SoundDocumentRole RoleOf(SoundGraphMemberKind kind) noexcept {
    return kind == SoundGraphMemberKind::Input    ? SoundDocumentRole::Input
           : kind == SoundGraphMemberKind::Output ? SoundDocumentRole::ValueOutput
                                                  : SoundDocumentRole::VariableGet;
}

// edits에서 node의 자리다(없으면 edits.Size()).
usize FindEdit(Span<const SoundNodePropertyEdit> edits, Guid node) noexcept {
    usize at = 0;
    while (at < edits.Size() && edits[at].node != node) {
        ++at;
    }

    return at;
}

// 앞의 edit가 이미 본 멤버인지다.
bool IsHandled(const SoundGraphMemberEditContext& context, const nodegraph::Graph& graph,
               Span<const SoundNodePropertyEdit> before, const nodegraph::GraphNode& node,
               const SoundDocumentNodeType& type) noexcept {
    for (const SoundNodePropertyEdit& edit : before) {
        const nodegraph::GraphNode* other = context.view.FindNode(graph, edit.node);
        const SoundDocumentNodeType* otherType =
            other != nullptr ? context.catalog.Find(other->type) : nullptr;
        if (otherType != nullptr && IsSameSoundMember(*other, *otherType, node, type)) {
            return true;
        }
    }

    return false;
}

// node의 멤버 노드를 문서 전체에서 모은다(자신도 넣는다).
Result<void> CollectMemberNodes(const SoundGraphMemberEditContext& context, Guid ownerGraph,
                                const nodegraph::GraphNode& node, const SoundDocumentNodeType& type,
                                Array<SoundGraphMemberNode>& out) noexcept {
    out.Clear();
    for (const nodegraph::Graph& graph : context.view.Document().graphs) {
        for (const nodegraph::GraphNode& other : graph.nodes) {
            const SoundDocumentNodeType* otherType = context.catalog.Find(other.type);
            const bool self = graph.id == ownerGraph && other.id == node.id;
            if (otherType == nullptr ||
                (!self && !IsSameSoundMember(other, *otherType, node, type))) {
                continue;
            }

            SoundGraphMemberNode member;
            member.graph = graph.id;
            member.node = other.id;
            member.role = otherType->role;
            if (auto added = out.TryPushBack(member); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

// properties의 이름 필드다(byte를 빌린다).
Result<StringView> ReadNewName(Span<const uint8> properties, const SoundDocumentNodeType& type,
                               Allocator& allocator) noexcept {
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator, properties, *SoundPropertiesSchema(type));
    return reader ? reader.Value().ReadText(SoundMemberNameField)
                  : Result<StringView>::Failure(reader.Error());
}

const nodegraph::NodeLayout* FindLayout(const nodegraph::GraphDocumentLayout& layout, Guid graph,
                                        Guid node) noexcept {
    for (const nodegraph::GraphLayout& each : layout.graphs) {
        for (usize at = 0; each.graph == graph && at < each.nodes.Size(); ++at) {
            if (each.nodes[at].node == node) {
                return &each.nodes[at];
            }
        }
    }

    return nullptr;
}

// 멤버의 이름이 편집 뒤에 겹치는지 본다. renamed는 앞의 다른 멤버가 새로 받은 이름이다.
Result<SoundGraphMemberNameReject> CheckNewName(const SoundGraphMemberEditContext& context,
                                                const SoundDocumentNodeType& type,
                                                Span<const SoundGraphMemberNode> nodes,
                                                StringView name,
                                                Span<const String> renamed) noexcept {
    for (const String& other : renamed) {
        if (EqualsIgnoringAsciiCase(other.View(), name)) {
            return Result<SoundGraphMemberNameReject>::Success(SoundGraphMemberNameReject::Taken);
        }
    }

    return CheckSoundGraphMemberName(context, KindOf(type.role), nodes, name);
}

} // namespace

Result<void> ShareSoundGraphMemberEdits(const SoundGraphMemberEditContext& context, Guid graph,
                                        Span<const SoundNodePropertyEdit> edits,
                                        nodegraph::GraphCommandList& list,
                                        SoundGraphMemberNameReject& reject) noexcept {
    reject = SoundGraphMemberNameReject::None;
    const nodegraph::Graph* owner = context.view.FindGraph(graph);
    if (owner == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Array<SoundGraphMemberNode> nodes(context.allocator);
    // 이 편집이 새로 준 이름이다. 입력과 값 출력은 이름 공간이 같고 변수는 다르다.
    Array<String> interfaceNames(context.allocator);
    Array<String> variableNames(context.allocator);
    for (usize index = 0; index < edits.Size(); ++index) {
        const SoundNodePropertyEdit& edit = edits[index];
        const nodegraph::GraphNode* node = context.view.FindNode(*owner, edit.node);
        if (node == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        const SoundDocumentNodeType* type = context.catalog.Find(node->type);
        if (type == nullptr || SoundNameScopeOf(type->role) == SoundNameScope::None ||
            IsHandled(context, *owner, edits.Left(index), *node, *type)) {
            continue;
        }

        if (auto collected = CollectMemberNodes(context, graph, *node, *type, nodes); !collected) {
            return collected;
        }

        auto before = ReadSoundMemberName(*node, *type, context.allocator);
        auto after = ReadNewName(edit.properties, *type, context.allocator);
        if (!before || !after) {
            return Result<void>::Failure(before ? after.Error() : before.Error());
        }

        if (before.Value() != after.Value()) {
            Array<String>& renamed = SoundNameScopeOf(type->role) == SoundNameScope::Variable
                                         ? variableNames
                                         : interfaceNames;
            auto checked =
                CheckNewName(context, *type, nodes.View(), after.Value(), renamed.View());
            if (!checked) {
                return Result<void>::Failure(checked.Error());
            }

            if (checked.Value() != SoundGraphMemberNameReject::None) {
                reject = checked.Value();
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (auto added = AddSoundName(context.allocator, after.Value(), renamed); !added) {
                return added;
            }
        }

        for (const SoundGraphMemberNode& member : nodes) {
            if (member.graph == graph && FindEdit(edits, member.node) != edits.Size()) {
                continue;
            }

            if (auto set = list.SetNodeProperties(member.graph, member.node, edit.properties);
                !set) {
                return set;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> CollectSoundGraphMemberTypes(SoundGraphMemberKind kind, bool patch,
                                          Array<SoundPinType>& out) noexcept {
    out.Clear();
    const SoundDocumentRole role = RoleOf(kind);
    for (const SoundDocumentNodeType& type : SoundDocumentNodeTypes()) {
        if (type.role != role || (type.patchOnly && !patch)) {
            continue;
        }

        if (auto added = out.TryPushBack(type.valueType); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ChangeSoundGraphMemberType(const SoundGraphMemberEditContext& context,
                                        Span<const SoundGraphMemberNode> nodes, SoundPinType type,
                                        const nodegraph::GraphDocumentLayout& layout,
                                        nodegraph::GraphCommandList& list) noexcept {
    if (nodes.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    for (const SoundGraphMemberNode& member : nodes) {
        const nodegraph::Graph* graph = context.view.FindGraph(member.graph);
        const nodegraph::GraphNode* node =
            graph != nullptr ? context.view.FindNode(*graph, member.node) : nullptr;
        const SoundDocumentNodeType* current =
            node != nullptr ? context.catalog.Find(node->type) : nullptr;
        const nodegraph::NodeLayout* placed = FindLayout(layout, member.graph, member.node);
        if (current == nullptr || placed == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (current->valueType == type) {
            continue;
        }

        const SoundDocumentNodeType* next =
            SoundNameScopeOf(current->role) != SoundNameScope::None
                ? FindSoundRoleType(current->role, type, context.patch)
                : nullptr;
        if (next == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto key = context.catalog.FindName(*next);
        auto name = ReadSoundMemberName(*node, *current, context.allocator);
        if (!key || !name) {
            return Result<void>::Failure(key ? name.Error() : key.Error());
        }

        const nodegraph::RegisteredNodeType* registered =
            context.view.Registry().FindNodeType(context.view.Document().domain, key.Value());
        if (registered == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        nodegraph::GraphNode replaced(context.allocator);
        replaced.id = node->id;
        replaced.type = key.Value();
        replaced.typeSchemaVersion = registered->descriptor.schemaVersion;
        replaced.enableState = node->enableState;
        nodegraph::NodePropertyWriter writer(context.allocator, *SoundPropertiesSchema(*next));
        if (auto written = writer.WriteText(SoundMemberNameField, name.Value()); !written) {
            return written;
        }

        auto properties = writer.Finish();
        if (!properties) {
            return Result<void>::Failure(properties.Error());
        }

        replaced.properties.bytes = Move(properties.Value());
        const Guid removed[] = {node->id};
        if (auto cut = list.RemoveNodes(member.graph, removed); !cut) {
            return cut;
        }

        if (auto added = list.AddNode(member.graph, replaced, *placed); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::soundgraph
