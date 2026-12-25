#include "SoundGraphMemberNames.h"
#include "SoundGraphNodePlacement.h"
#include "SoundValueRecord.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <NodeGraph/UniqueNodeName.h>
#include <NodeGraphTools/GraphActions.h>
#include <NodeGraphTools/GraphText.h>
#include <Object/ObjectRegistry.h>
#include <SoundGraph/SoundGraphRecords.generated.h>
#include <SoundGraph/SoundGraphRecords.h>
#include <SoundGraphTools/SoundGraphMemberEdits.h>

// SoundGraph 멤버 편집 명령이다(Docs/Design/AudioSystem 3.60a.7절).
namespace rocks::soundgraph {

namespace {

SoundDocumentRole NewMemberRole(SoundGraphMemberKind kind) noexcept {
    return kind == SoundGraphMemberKind::Input    ? SoundDocumentRole::Input
           : kind == SoundGraphMemberKind::Output ? SoundDocumentRole::ValueOutput
                                                  : SoundDocumentRole::VariableGet;
}

const nodegraph::GraphNode* FindNode(const nodegraph::GraphReadView& view, Guid graph,
                                     Guid id) noexcept {
    const nodegraph::Graph* found = view.FindGraph(graph);
    if (found == nullptr) {
        return nullptr;
    }

    for (const nodegraph::GraphNode& node : found->nodes) {
        if (node.id == id) {
            return &node;
        }
    }

    return nullptr;
}

bool ContainsNode(Span<const SoundGraphMemberNode> nodes, Guid id) noexcept {
    for (const SoundGraphMemberNode& node : nodes) {
        if (node.node == id) {
            return true;
        }
    }

    return false;
}

// Record의 이름만 name으로 바꾼 Record다. 나머지 필드(배열 포함)는 그대로다.
template <class Properties>
Result<Array<uint8>> RenameRecord(const SoundGraphMemberEditContext& context,
                                  Span<const uint8> record, StringView name) noexcept {
    Properties properties(context.registry.ObjectAllocator());
    if (auto loaded = LoadSoundRecord(context.registry, context.access, context.allocator, record,
                                      properties);
        !loaded) {
        return Result<Array<uint8>>::Failure(loaded.Error());
    }

    if (auto named = properties.name.TryAssign(name); !named) {
        return Result<Array<uint8>>::Failure(named.Error());
    }

    return SaveSoundRecord(context.registry, context.access, context.allocator, properties);
}

Result<Array<uint8>> RenameProperties(const SoundGraphMemberEditContext& context,
                                      const nodegraph::GraphNode& node, SoundDocumentRole role,
                                      StringView name) noexcept {
    const Span<const uint8> record = node.properties.bytes.View();
    switch (role) {
    case SoundDocumentRole::Input:
        return RenameRecord<SoundGraphInputProperties>(context, record, name);
    case SoundDocumentRole::ValueOutput:
        return RenameRecord<SoundGraphOutputProperties>(context, record, name);
    case SoundDocumentRole::VariableGet:
    case SoundDocumentRole::VariableSet:
    case SoundDocumentRole::VariableGetDelayed:
        return RenameRecord<SoundVariableProperties>(context, record, name);
    default:
        return Result<Array<uint8>>::Failure(ErrorCode::InvalidArgument);
    }
}

Result<Name> TypeName(const SoundGraphMemberEditContext& context,
                      const SoundDocumentNodeType* type) noexcept {
    return type != nullptr ? context.catalog.FindName(*type)
                           : Result<Name>::Failure(ErrorCode::InvalidArgument);
}

// 붙여넣기에서 새 이름을 받은 멤버다. 같은 멤버의 나머지 노드가 같은 속성을 쓴다.
struct PastedMember {
    explicit PastedMember(Allocator& allocator) noexcept : before(allocator), after(allocator) {
    }

    SoundPinType value = SoundPinType::Float;
    Array<uint8> before;
    Array<uint8> after;
};

// 문서에 node와 같은 멤버의 노드가 있는지다. role이 있으면 그 역할의 노드만 본다.
bool HasSameMember(const SoundGraphMemberEditContext& context, const nodegraph::GraphNode& node,
                   const SoundDocumentNodeType& type,
                   Optional<SoundDocumentRole> role = {}) noexcept {
    for (const nodegraph::Graph& graph : context.view.Document().graphs) {
        for (const nodegraph::GraphNode& other : graph.nodes) {
            const SoundDocumentNodeType* found = context.catalog.Find(other.type);
            if (found != nullptr && (!role || found->role == *role) &&
                IsSameSoundMember(other, *found, node, type)) {
                return true;
            }
        }
    }

    return false;
}

void RemoveEdges(Array<nodegraph::GraphEdge>& edges, Guid node) noexcept {
    usize kept = 0;
    for (usize index = 0; index < edges.Size(); ++index) {
        if (edges[index].fromNode != node && edges[index].toNode != node) {
            edges[kept++] = edges[index];
        }
    }

    while (edges.Size() > kept) {
        (void)edges.TryPopBack();
    }
}

// 조각의 모든 노드다: 고른 노드, 그 뒤로 하위 그래프의 노드(NodeGraph 10.2절). 노드 목록이 바뀔
// 때까지 유효하다.
Result<void> ListPastedNodes(nodegraph::GraphFragment& fragment,
                             Array<nodegraph::GraphFragmentNode*>& out) noexcept {
    out.Clear();
    const auto append = [&out](Array<nodegraph::GraphFragmentNode>& nodes) noexcept {
        for (nodegraph::GraphFragmentNode& node : nodes) {
            if (auto added = out.TryPushBack(&node); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    };

    if (auto added = append(fragment.nodes); !added) {
        return added;
    }

    for (nodegraph::GraphFragmentGraph& graph : fragment.graphs) {
        if (auto added = append(graph.nodes); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 변수를 쓰는 노드는 하나다. 문서나 조각의 앞에 이미 있는 Set을 조각에서 뺀다. 이름을 정한 뒤에
// 부른다.
Result<uint32> RemoveExtraSetters(const SoundGraphMemberEditContext& context,
                                  nodegraph::GraphFragment& fragment) noexcept {
    Array<nodegraph::GraphFragmentNode*> nodes(context.allocator);
    if (auto listed = ListPastedNodes(fragment, nodes); !listed) {
        return Result<uint32>::Failure(listed.Error());
    }

    // 앞에서 남기기로 한 Set이다. 노드를 빼기 전까지만 가리킨다.
    Array<const nodegraph::GraphNode*> setters(context.allocator);
    Array<Guid> extras(context.allocator);
    for (const nodegraph::GraphFragmentNode* pasted : nodes) {
        const nodegraph::GraphNode& node = pasted->node;
        const SoundDocumentNodeType* type = context.catalog.Find(node.type);
        if (type == nullptr || type->role != SoundDocumentRole::VariableSet) {
            continue;
        }

        bool extra = HasSameMember(context, node, *type, SoundDocumentRole::VariableSet);
        for (usize at = 0; at < setters.Size() && !extra; ++at) {
            const SoundDocumentNodeType* other = context.catalog.Find(setters[at]->type);
            extra = other != nullptr && IsSameSoundMember(*setters[at], *other, node, *type);
        }

        auto added = extra ? extras.TryPushBack(node.id) : setters.TryPushBack(&node);
        if (!added) {
            return Result<uint32>::Failure(added.Error());
        }
    }

    const auto removeFrom = [](Array<nodegraph::GraphFragmentNode>& list, Guid id) noexcept {
        for (usize at = list.Size(); at > 0; --at) {
            if (list[at - 1].node.id == id) {
                (void)list.TryRemoveAt(at - 1); // 있는 자리라 실패하지 않는다.
            }
        }
    };

    for (const Guid& id : extras) {
        removeFrom(fragment.nodes, id);
        RemoveEdges(fragment.edges, id);
        RemoveEdges(fragment.externalEdges, id);
        for (nodegraph::GraphFragmentGraph& graph : fragment.graphs) {
            removeFrom(graph.nodes, id);
            RemoveEdges(graph.edges, id);
        }
    }

    return Result<uint32>::Success(static_cast<uint32>(extras.Size()));
}

// 조각에서 scope의 멤버만 고친다.
Result<void> PreparePastedNames(const SoundGraphMemberEditContext& context, SoundNameScope scope,
                                nodegraph::GraphFragment& fragment) noexcept {
    Allocator& allocator = context.allocator;
    Array<String> documentNames(allocator);
    if (auto collected = CollectSoundMemberNames(context.view.Document(), context.catalog, scope,
                                                 allocator, documentNames);
        !collected) {
        return collected;
    }

    // 새 이름이 피할 것이다: 문서, 채널 핀, 조각의 모든 이름.
    Array<String> avoided(allocator);
    if (auto collected = CollectUnavailableSoundNames(context.view.Document(), context.catalog,
                                                      scope, context.patch, allocator, avoided);
        !collected) {
        return collected;
    }

    Array<nodegraph::GraphFragmentNode*> pastedNodes(allocator);
    if (auto listed = ListPastedNodes(fragment, pastedNodes); !listed) {
        return listed;
    }

    const bool reserved = context.patch && scope == SoundNameScope::Interface;
    for (const nodegraph::GraphFragmentNode* pasted : pastedNodes) {
        const SoundDocumentNodeType* type = context.catalog.Find(pasted->node.type);
        if (type == nullptr || SoundNameScopeOf(type->role) != scope) {
            continue;
        }

        auto name = ReadSoundMemberName(pasted->node, *type, allocator);
        if (!name && name.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(name.Error());
        }

        if (name) {
            if (auto added = AddSoundName(allocator, name.Value(), avoided); !added) {
                return added;
            }
        }
    }

    Array<PastedMember> renamed(allocator);
    // 앞에서 본 조각 노드의 최종 이름이다. 값 출력끼리의 겹침을 본다.
    Array<String> used(allocator);
    for (nodegraph::GraphFragmentNode* pasted : pastedNodes) {
        nodegraph::GraphNode& node = pasted->node;
        const SoundDocumentNodeType* type = context.catalog.Find(node.type);
        if (type == nullptr || SoundNameScopeOf(type->role) != scope) {
            continue;
        }

        auto current = ReadSoundMemberName(node, *type, allocator);
        if (!current || current.Value().IsEmpty()) {
            continue;
        }

        const StringView name = current.Value();
        const bool output = type->role == SoundDocumentRole::ValueOutput;
        const bool taken = nodegraph::IsNodeNameTaken(documentNames.View(), name);
        const bool clash = (reserved && IsSoundChannelPinName(name)) ||
                           (output ? taken || nodegraph::IsNodeNameTaken(used.View(), name)
                                   : taken && !HasSameMember(context, node, *type));
        if (!clash) {
            if (auto added = AddSoundName(allocator, name, used); !added) {
                return added;
            }

            continue;
        }

        const PastedMember* same = nullptr;
        for (const PastedMember& member : renamed) {
            if (!output && member.value == type->valueType &&
                SameSoundRecord(member.before.View(), node.properties.bytes.View())) {
                same = &member;
                break;
            }
        }

        if (same == nullptr) {
            StringBuilder<> unique(allocator);
            if (auto made = nodegraph::MakeUniqueNodeName(avoided.View(), name, unique); !made) {
                return made;
            }

            auto properties = RenameProperties(context, node, type->role, unique.View());
            if (!properties) {
                return Result<void>::Failure(properties.Error());
            }

            for (Array<String>* names : {&avoided, &used}) {
                if (auto added = AddSoundName(allocator, unique.View(), *names); !added) {
                    return added;
                }
            }

            PastedMember member(allocator);
            member.value = type->valueType;
            member.after = Move(properties.Value());
            if (auto copied = member.before.TryAppend(node.properties.bytes.View()); !copied) {
                return copied;
            }

            if (auto pushed = renamed.TryPushBack(Move(member)); !pushed) {
                return pushed;
            }

            same = &renamed[renamed.Size() - 1];
        }

        node.properties.bytes.Clear();
        if (auto copied = node.properties.bytes.TryAppend(same->after.View()); !copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<SoundGraphMemberNameReject>
CheckSoundGraphMemberName(const SoundGraphMemberEditContext& context, SoundGraphMemberKind kind,
                          Span<const SoundGraphMemberNode> nodes, StringView text) noexcept {
    using Checked = Result<SoundGraphMemberNameReject>;
    if (text.IsEmpty()) {
        return Checked::Success(SoundGraphMemberNameReject::Empty);
    }

    if (text.ByteCount() > MaxSoundGraphMemberNameBytes) {
        return Checked::Success(SoundGraphMemberNameReject::TooLong);
    }

    const SoundNameScope scope = SoundNameScopeOf(NewMemberRole(kind));
    if (context.patch && scope == SoundNameScope::Interface && IsSoundChannelPinName(text)) {
        return Checked::Success(SoundGraphMemberNameReject::Reserved);
    }

    for (const nodegraph::Graph& graph : context.view.Document().graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const SoundDocumentNodeType* type = context.catalog.Find(node.type);
            if (type == nullptr || SoundNameScopeOf(type->role) != scope ||
                ContainsNode(nodes, node.id)) {
                continue;
            }

            auto name = ReadSoundMemberName(node, *type, context.allocator);
            if (!name) {
                return Checked::Failure(name.Error());
            }

            if (EqualsIgnoringAsciiCase(name.Value(), text)) {
                return Checked::Success(SoundGraphMemberNameReject::Taken);
            }
        }
    }

    return Checked::Success(SoundGraphMemberNameReject::None);
}

Result<Guid> AddSoundGraphMember(const SoundGraphMemberEditContext& context,
                                 SoundGraphMemberKind kind, const SoundGraphMemberSpot& spot,
                                 nodegraph::GraphIdSource& ids,
                                 nodegraph::GraphCommandList& list) noexcept {
    const SoundDocumentRole role = NewMemberRole(kind);
    const SoundDocumentNodeType* type = FindSoundRoleType(role, SoundPinType::Float, context.patch);
    auto key = TypeName(context, type);
    if (!key) {
        return Result<Guid>::Failure(key.Error());
    }

    StringBuilder<> name(context.allocator);
    if (auto made = MakeSoundMemberName(context, role, SoundMemberBaseName(role), name); !made) {
        return Result<Guid>::Failure(made.Error());
    }

    nodegraph::NodePropertyWriter writer(context.allocator, *SoundPropertiesSchema(*type));
    if (auto written = writer.WriteText(SoundMemberNameField, name.View()); !written) {
        return Result<Guid>::Failure(written.Error());
    }

    auto properties = writer.Finish();
    return properties
               ? PlaceSoundNode(context, key.Value(), properties.Value().View(), spot, ids, list)
               : Result<Guid>::Failure(properties.Error());
}

Result<void> RenameSoundGraphMember(const SoundGraphMemberEditContext& context,
                                    Span<const SoundGraphMemberNode> nodes, StringView text,
                                    nodegraph::GraphCommandList& list,
                                    SoundGraphMemberNameReject& reject) noexcept {
    reject = SoundGraphMemberNameReject::None;
    if (nodes.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const SoundDocumentRole first = nodes[0].role;
    const SoundGraphMemberKind kind =
        first == SoundDocumentRole::Input         ? SoundGraphMemberKind::Input
        : first == SoundDocumentRole::ValueOutput ? SoundGraphMemberKind::Output
                                                  : SoundGraphMemberKind::Variable;
    auto checked = CheckSoundGraphMemberName(context, kind, nodes, text);
    if (!checked) {
        return Result<void>::Failure(checked.Error());
    }

    if (checked.Value() != SoundGraphMemberNameReject::None) {
        reject = checked.Value();
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const SoundGraphMemberNode& each : nodes) {
        const nodegraph::GraphNode* node = FindNode(context.view, each.graph, each.node);
        const SoundDocumentNodeType* type =
            node != nullptr ? context.catalog.Find(node->type) : nullptr;
        if (type == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto name = ReadSoundMemberName(*node, *type, context.allocator);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (name.Value() == text) {
            continue;
        }

        auto properties = RenameProperties(context, *node, type->role, text);
        if (!properties) {
            return Result<void>::Failure(properties.Error());
        }

        if (auto set = list.SetNodeProperties(each.graph, each.node, properties.Value().View());
            !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

Result<void> RemoveSoundGraphMember(Span<const SoundGraphMemberNode> nodes, Allocator& allocator,
                                    nodegraph::GraphCommandList& list) noexcept {
    // 같은 그래프의 노드는 이어져 있다(문서 순서). 그래프마다 명령 하나다.
    Array<Guid> ids(allocator);
    for (usize index = 0; index < nodes.Size(); ++index) {
        if (auto pushed = ids.TryPushBack(nodes[index].node); !pushed) {
            return pushed;
        }

        if (index + 1 < nodes.Size() && nodes[index + 1].graph == nodes[index].graph) {
            continue;
        }

        if (auto removed = list.RemoveNodes(nodes[index].graph, ids.View()); !removed) {
            return removed;
        }

        ids.Clear();
    }

    return Result<void>::Success();
}

Result<Guid> DuplicateSoundGraphMember(const SoundGraphMemberEditContext& context,
                                       const SoundGraphMemberNode& node,
                                       const SoundGraphMemberSpot& spot,
                                       nodegraph::GraphIdSource& ids,
                                       nodegraph::GraphCommandList& list) noexcept {
    const nodegraph::GraphNode* source = FindNode(context.view, node.graph, node.node);
    const SoundDocumentNodeType* type =
        source != nullptr ? context.catalog.Find(source->type) : nullptr;
    if (type == nullptr) {
        return Result<Guid>::Failure(ErrorCode::NotFound);
    }

    auto current = ReadSoundMemberName(*source, *type, context.allocator);
    if (!current) {
        return Result<Guid>::Failure(current.Error());
    }

    const StringView base =
        current.Value().IsEmpty() ? SoundMemberBaseName(type->role) : current.Value();
    StringBuilder<> name(context.allocator);
    if (auto made = MakeSoundMemberName(context, type->role, base, name); !made) {
        return Result<Guid>::Failure(made.Error());
    }

    auto properties = RenameProperties(context, *source, type->role, name.View());
    return properties
               ? PlaceSoundNode(context, source->type, properties.Value().View(), spot, ids, list)
               : Result<Guid>::Failure(properties.Error());
}

Result<Guid> PlaceSoundGraphMember(const SoundGraphMemberEditContext& context,
                                   const SoundGraphMemberNode& node, SoundDocumentRole role,
                                   const SoundGraphMemberSpot& spot, nodegraph::GraphIdSource& ids,
                                   nodegraph::GraphCommandList& list) noexcept {
    const nodegraph::GraphNode* source = FindNode(context.view, node.graph, node.node);
    const SoundDocumentNodeType* type =
        source != nullptr ? context.catalog.Find(source->type) : nullptr;
    if (type == nullptr) {
        return Result<Guid>::Failure(ErrorCode::NotFound);
    }

    const Span<const uint8> properties = source->properties.bytes.View();
    if (type->role == SoundDocumentRole::Input) {
        return PlaceSoundNode(context, source->type, properties, spot, ids, list);
    }

    if (SoundNameScopeOf(type->role) != SoundNameScope::Variable ||
        SoundNameScopeOf(role) != SoundNameScope::Variable) {
        return Result<Guid>::Failure(ErrorCode::InvalidArgument);
    }

    auto key = TypeName(context, FindSoundRoleType(role, type->valueType, context.patch));
    return key ? PlaceSoundNode(context, key.Value(), properties, spot, ids, list)
               : Result<Guid>::Failure(key.Error());
}

Result<uint32> PrepareSoundGraphPaste(const SoundGraphMemberEditContext& context,
                                      nodegraph::GraphFragment& fragment) noexcept {
    for (const SoundNameScope scope : {SoundNameScope::Interface, SoundNameScope::Variable}) {
        if (auto prepared = PreparePastedNames(context, scope, fragment); !prepared) {
            return Result<uint32>::Failure(prepared.Error());
        }
    }

    return RemoveExtraSetters(context, fragment);
}

} // namespace rocks::soundgraph
