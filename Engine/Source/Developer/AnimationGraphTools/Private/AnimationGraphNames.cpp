#include "AnimationNodeNames.h"
#include "AnimationValueRecord.h"

#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraphTools/AnimationGraphNames.h>
#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks {

namespace animation_graph_names {

using nodegraph::Graph;
using nodegraph::GraphDocument;
using nodegraph::GraphNode;

constexpr StringView SyncGroupFields[] = {"syncGroup", "requiredSyncGroup"};

// 문서에서 찾은 노드와 그것이 든 그래프다.
struct Owner {
    const Graph* graph = nullptr;
    const AnimationNodeType* type = nullptr;
    Guid node;
};

bool HasField(const TypeSchema& schema, StringView name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return true;
        }
    }

    return false;
}

Result<void> AddName(StringView text, Allocator& allocator, Array<String>& out) noexcept {
    if (NameTextEquals(text, StringView())) {
        return Result<void>::Success();
    }

    String name(allocator);
    if (auto copied = name.TryAppend(text); !copied) {
        return copied;
    }

    return out.TryPushBack(Move(name));
}

// 읽은 이름을 더한다. 읽지 못한 노드는 건너뛴다.
Result<void> AddRead(const Result<StringView>& read, Allocator& allocator,
                     Array<String>& out) noexcept {
    if (read) {
        return AddName(read.Value(), allocator, out);
    }

    return read.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(read.Error())
                                                  : Result<void>::Success();
}

// 이름순으로 놓고 같은 이름을 하나만 남긴다.
void SortNames(Array<String>& names) noexcept {
    algo::Sort(names.View(), [](const String& left, const String& right) noexcept {
        return nodegraph::CompareNameText(left.View(), right.View()) < 0;
    });
    usize kept = 0;
    for (usize index = 0; index < names.Size(); ++index) {
        if (kept != 0 && NameTextEquals(names[kept - 1].View(), names[index].View())) {
            continue;
        }

        if (kept != index) {
            names[kept] = Move(names[index]);
        }

        ++kept;
    }

    if (kept < names.Size()) {
        // 끝을 빼는 일이라 실패하지 않는다.
        (void)names.TryRemoveAt(kept, names.Size() - kept);
    }
}

Result<void> AddSyncGroups(const GraphNode& node, const AnimationNodeType& type,
                           Allocator& allocator, Array<String>& out) noexcept {
    for (const StringView field : SyncGroupFields) {
        if (type.properties == nullptr || !HasField(type.properties(), field)) {
            continue;
        }

        auto reader = OpenAnimationNodeProperties(type, node.properties.bytes.View(), allocator);
        const Result<StringView> read =
            reader ? reader.Value().ReadText(field) : Result<StringView>::Failure(reader.Error());
        if (auto added = AddRead(read, allocator, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 이름이 하나인 노드가 kind의 목록에 드는지다.
bool IsNamedBy(const AnimationNodeType& type, AnimationGraphNameKind kind) noexcept {
    switch (kind) {
    case AnimationGraphNameKind::SavedPose:
        return type.kind == AnimationNodeKind::SavePose;
    case AnimationGraphNameKind::StateMachine:
        return type.kind == AnimationNodeKind::StateMachine;
    case AnimationGraphNameKind::TransitionRequest:
        return type.key == AnimationTransitionRequestedNodeKey;
    case AnimationGraphNameKind::SyncGroup:
        break;
    }

    return false;
}

Owner FindOwner(const GraphDocument& document, const AnimationGraphCatalog& catalog,
                Guid graph) noexcept {
    Guid wanted;
    for (const Graph& each : document.graphs) {
        if (each.id == graph) {
            wanted = each.ownerNode;
        }
    }

    if (wanted == Guid{}) {
        return {};
    }

    for (const Graph& each : document.graphs) {
        for (const GraphNode& node : each.nodes) {
            if (node.id == wanted) {
                return {.graph = &each, .type = catalog.Find(node.type), .node = node.id};
            }
        }
    }

    return {};
}

// graph를 담은 상태 기계의 노드다. 상태의 그래프 안이거나 상태 기계 밖이면 빈 id다.
Guid FindEnclosingMachine(const GraphDocument& document, const AnimationGraphCatalog& catalog,
                          Guid graph) noexcept {
    // 주인이 서로 물린 문서에서도 끝나게 한다.
    for (usize depth = 0; depth < document.graphs.Size(); ++depth) {
        const Owner owner = FindOwner(document, catalog, graph);
        if (owner.graph == nullptr) {
            return {};
        }

        if (owner.type != nullptr && owner.type->kind == AnimationNodeKind::StateMachine) {
            return owner.node;
        }

        if (owner.type != nullptr && owner.type->kind == AnimationNodeKind::State) {
            return {};
        }

        graph = owner.graph->id;
    }

    return {};
}

// 상태 기계 machine이 가진 그래프의 상태를 더한다.
Result<void> AddStates(const GraphDocument& document, const AnimationGraphCatalog& catalog,
                       Guid machine, Allocator& allocator, Array<String>& out) noexcept {
    for (const Graph& graph : document.graphs) {
        if (!(graph.ownerNode == machine)) {
            continue;
        }

        for (const GraphNode& node : graph.nodes) {
            const AnimationNodeType* const type = catalog.Find(node.type);
            if (type == nullptr || type->kind != AnimationNodeKind::State) {
                continue;
            }

            if (auto added = AddRead(ReadAnimationNodeName(node, *type, allocator), allocator, out);
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace animation_graph_names

Result<void> CollectAnimationGraphNames(const nodegraph::GraphDocument& document,
                                        const AnimationGraphCatalog& catalog,
                                        AnimationGraphNameKind kind, Allocator& allocator,
                                        Array<String>& out) noexcept {
    using namespace animation_graph_names;
    out.Clear();
    for (const Graph& graph : document.graphs) {
        for (const GraphNode& node : graph.nodes) {
            const AnimationNodeType* const type = catalog.Find(node.type);
            if (type == nullptr) {
                continue;
            }

            Result<void> added = Result<void>::Success();
            if (kind == AnimationGraphNameKind::SyncGroup) {
                added = AddSyncGroups(node, *type, allocator, out);
            } else if (IsNamedBy(*type, kind)) {
                added = AddRead(ReadAnimationNodeName(node, *type, allocator), allocator, out);
            }

            if (!added) {
                out.Clear();
                return added;
            }
        }
    }

    SortNames(out);
    return Result<void>::Success();
}

Result<void> CollectAnimationStateNames(const nodegraph::GraphDocument& document,
                                        const AnimationGraphCatalog& catalog,
                                        const AnimationGraphMemberNode& reader, StringView machine,
                                        Allocator& allocator, Array<String>& out) noexcept {
    using namespace animation_graph_names;
    out.Clear();
    Result<void> added = Result<void>::Success();
    if (NameTextEquals(machine, StringView())) {
        const Guid enclosing = FindEnclosingMachine(document, catalog, reader.graph);
        if (!(enclosing == Guid{})) {
            added = AddStates(document, catalog, enclosing, allocator, out);
        }
    } else {
        for (const Graph& graph : document.graphs) {
            for (const GraphNode& node : graph.nodes) {
                const AnimationNodeType* const type = catalog.Find(node.type);
                if (!added || type == nullptr || type->kind != AnimationNodeKind::StateMachine) {
                    continue;
                }

                const auto same =
                    IsAnimationNodeText(node, *type, AnimationNodeNameField, machine, allocator);
                if (!same) {
                    added = Result<void>::Failure(same.Error());
                } else if (same.Value()) {
                    added = AddStates(document, catalog, node.id, allocator, out);
                }
            }
        }
    }

    if (!added) {
        out.Clear();
        return added;
    }

    SortNames(out);
    return Result<void>::Success();
}

} // namespace rocks
