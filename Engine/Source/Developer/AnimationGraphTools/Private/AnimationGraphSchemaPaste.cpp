#include "AnimationNodeNames.h"
#include "AnimationValueRecord.h"

#include <AnimationGraph/AnimationGraphRole.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraphTools/AnimationGraphSchema.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringBuilder.h>
#include <NodeGraph/GraphPasteContext.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/UniqueNodeName.h>

// 붙인 노드의 이름을 고친다(Docs/Design/AnimationGraph 25.3절). 이름의 규칙은 컴파일러와 같다.
namespace rocks {

namespace animation_graph_schema_paste {

using nodegraph::GraphNode;
using nodegraph::GraphPasteContext;
using nodegraph::GraphPasteSubgraph;

// 이름이 겹치지 않아야 하는 묶음마다 하나씩이다. 분기점과 별칭은 상태와 같은 묶음이다.
constexpr AnimationNodeKind NameGroups[] = {
    AnimationNodeKind::State, AnimationNodeKind::StateMachine, AnimationNodeKind::SavePose,
    AnimationNodeKind::CallGraph};

// 이름이 있는 붙인 노드 하나다.
struct PastedName {
    explicit PastedName(Allocator& allocator) noexcept : old(allocator), name(allocator) {
    }

    bool IsChanged() const noexcept {
        return !(old.View() == name.View());
    }

    usize node = 0;
    AnimationNodeKind kind = AnimationNodeKind::State;
    String old;
    // 새 이름이다. 정하기 전에는 비어 있다.
    String name;
    // 옛 이름이 같은 붙인 노드가 또 있다. 이름으로 가리키면 어느 것인지 알 수 없다.
    bool isShared = false;
};

// base가 names와 겹치지 않을 때까지 뒤에 수를 붙인다. 이름의 상한을 넘으면 base를 줄인다.
Result<void> MakePastedName(Span<const String> names, StringView base,
                            StringBuilder<>& out) noexcept {
    if (auto made = nodegraph::MakeUniqueNodeName(names, base, out);
        !made || out.View().ByteCount() <= AnimationMaxNameBytes) {
        return made;
    }

    // 줄인 이름이 비어 있어도 수를 붙인다. 이름이 바뀐 까닭이 보인다. 이름 N개면 N + 1번 안에
    // 끝난다.
    for (uint32 number = 1;; ++number) {
        usize digits = 1;
        for (uint32 rest = number; rest >= 10; rest /= 10) {
            ++digits;
        }

        out.Clear();
        const StringView kept = base.LeftBytesAtCodePoint(AnimationMaxNameBytes - 1 - digits);
        if (auto formatted = out.TryAppendFormat("{}_{}", kept, number); !formatted) {
            return formatted;
        }

        if (!nodegraph::IsNodeNameTaken(names, out.View())) {
            return Result<void>::Success();
        }
    }
}

class PastedNames {
public:
    PastedNames(const nodegraph::GraphDocument& document, const AnimationGraphCatalog& catalog,
                const GraphPasteContext& context, Allocator& allocator,
                Span<GraphNode> nodes) noexcept
        : document_(document), catalog_(catalog), context_(context), allocator_(allocator),
          nodes_(nodes), names_(allocator), targetMachine_(allocator) {
    }

    Result<void> Run() noexcept {
        if (context_.nodeGraphs.Size() != nodes_.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto collected = Collect(); !collected || names_.IsEmpty()) {
            return collected;
        }

        for (const AnimationNodeKind group : NameGroups) {
            if (auto chosen = Choose(group); !chosen) {
                return chosen;
            }
        }

        if (auto written = WriteNames(); !written) {
            return written;
        }

        return FollowNames();
    }

private:
    // 이름을 볼 붙인 노드를 모은다. 함께 붙는 상태 기계의 안에 있는 상태는 이미 겹치지 않는다.
    Result<void> Collect() noexcept {
        for (usize index = 0; index < nodes_.Size(); ++index) {
            const AnimationNodeType* type = catalog_.Find(nodes_[index].type);
            const bool isPart = type != nullptr && IsAnimationMachinePart(type->kind);
            const bool isNamed =
                isPart || (type != nullptr && (type->kind == AnimationNodeKind::StateMachine ||
                                               type->kind == AnimationNodeKind::SavePose ||
                                               type->kind == AnimationNodeKind::CallGraph));
            if (!isNamed || (isPart && !(context_.nodeGraphs[index] == context_.graph))) {
                continue;
            }

            PastedName entry(allocator_);
            entry.node = index;
            entry.kind = type->kind;
            auto read = ReadText(nodes_[index], *type, AnimationNodeNameField, entry.old);
            if (!read) {
                return Result<void>::Failure(read.Error());
            }

            if (!read.Value() || NameTextEquals(entry.old.View(), StringView())) {
                continue;
            }

            for (PastedName& other : names_) {
                if (other.kind == entry.kind &&
                    NameTextEquals(other.old.View(), entry.old.View())) {
                    other.isShared = true;
                    entry.isShared = true;
                }
            }

            if (auto added = names_.TryPushBack(Move(entry)); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // group의 새 이름을 정한다. 겹치지 않는 이름을 먼저 모두 그대로 두고, 나머지가 그것까지
    // 피한다.
    Result<void> Choose(AnimationNodeKind group) noexcept {
        Array<String> taken(allocator_);
        if (auto collected = CollectTaken(group, taken); !collected) {
            return collected;
        }

        for (PastedName& entry : names_) {
            if (!SharesAnimationName(entry.kind, group) ||
                nodegraph::IsNodeNameTaken(taken.View(), entry.old.View())) {
                continue;
            }

            if (auto set = SetName(entry, entry.old.View(), taken); !set) {
                return set;
            }
        }

        for (PastedName& entry : names_) {
            if (!SharesAnimationName(entry.kind, group) || !entry.name.IsEmpty()) {
                continue;
            }

            StringBuilder<> name(allocator_);
            if (auto made = MakePastedName(taken.View(), entry.old.View(), name); !made) {
                return made;
            }

            if (auto set = SetName(entry, name.View(), taken); !set) {
                return set;
            }
        }

        return Result<void>::Success();
    }

    // 문서가 이미 쓰는 이름이다. 상태는 붙일 그래프에서만 본다.
    Result<void> CollectTaken(AnimationNodeKind group, Array<String>& out) const noexcept {
        for (const nodegraph::Graph& graph : document_.graphs) {
            if (IsAnimationMachinePart(group) && !(graph.id == context_.graph)) {
                continue;
            }

            if (auto collected =
                    CollectAnimationNodeNamesIn(graph, group, catalog_, allocator_, out);
                !collected) {
                return collected;
            }
        }

        return Result<void>::Success();
    }

    Result<void> SetName(PastedName& entry, StringView name, Array<String>& taken) noexcept {
        if (auto assigned = entry.name.TryAssign(name); !assigned) {
            return assigned;
        }

        String copy(allocator_);
        if (auto assigned = copy.TryAssign(name); !assigned) {
            return assigned;
        }

        return taken.TryPushBack(Move(copy));
    }

    Result<void> WriteNames() noexcept {
        for (const PastedName& entry : names_) {
            if (!entry.IsChanged()) {
                continue;
            }

            if (auto written =
                    WriteText(nodes_[entry.node], AnimationNodeNameField, entry.name.View());
                !written) {
                return written;
            }
        }

        return Result<void>::Success();
    }

    // 함께 붙인 노드가 읽는 이름을 고친다. 옛 이름의 표로 한 번만 고친다.
    Result<void> FollowNames() noexcept {
        for (const nodegraph::Graph& graph : document_.graphs) {
            if (!context_.isSourceGraph || !(graph.id == context_.graph)) {
                continue;
            }

            if (auto read = ReadAnimationMachineName(document_, catalog_, graph, allocator_,
                                                     targetMachine_);
                !read) {
                return read;
            }
        }

        for (usize index = 0; index < nodes_.Size(); ++index) {
            const AnimationNodeType* type = catalog_.Find(nodes_[index].type);
            Result<void> followed = Result<void>::Success();
            if (type != nullptr && type->kind == AnimationNodeKind::UsePose) {
                followed = Follow(nodes_[index], *type, AnimationNodeNameField,
                                  AnimationNodeKind::SavePose);
            } else if (type != nullptr && ReadsAnimationStateMachine(type->key)) {
                followed = FollowMachine(index, *type);
            }

            if (!followed) {
                return followed;
            }
        }

        return Result<void>::Success();
    }

    // 값 노드가 가리키는 상태 기계를 먼저 정한다. 함께 붙인 상태 기계의 안에서는 상태의 이름이
    // 바뀌지 않으므로 고칠 것이 없다.
    Result<void> FollowMachine(usize index, const AnimationNodeType& type) noexcept {
        GraphNode& node = nodes_[index];
        String machine(allocator_);
        auto read = ReadText(node, type, AnimationNodeMachineField, machine);
        if (!read || !read.Value()) {
            return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
        }

        bool readsTarget = false;
        if (NameTextEquals(machine.View(), StringView())) {
            readsTarget = IsInTargetMachine(context_.nodeGraphs[index]);
        } else if (Find(AnimationNodeKind::StateMachine, machine.View()) != nullptr) {
            return Follow(node, type, AnimationNodeMachineField, AnimationNodeKind::StateMachine);
        } else {
            readsTarget =
                !targetMachine_.IsEmpty() && NameTextEquals(machine.View(), targetMachine_.View());
        }

        return readsTarget && ReadsAnimationState(type.key)
                   ? Follow(node, type, AnimationNodeStateField, AnimationNodeKind::State)
                   : Result<void>::Success();
    }

    // node의 field가 붙인 노드의 옛 이름이면 새 이름으로 고친다.
    Result<void> Follow(GraphNode& node, const AnimationNodeType& type, StringView field,
                        AnimationNodeKind kind) noexcept {
        String text(allocator_);
        auto read = ReadText(node, type, field, text);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        const PastedName* target = read.Value() ? Find(kind, text.View()) : nullptr;
        return target != nullptr && target->IsChanged() && !target->isShared
                   ? WriteText(node, field, target->name.View())
                   : Result<void>::Success();
    }

    const PastedName* Find(AnimationNodeKind kind, StringView old) const noexcept {
        for (const PastedName& entry : names_) {
            if (entry.kind == kind && NameTextEquals(entry.old.View(), old)) {
                return &entry;
            }
        }

        return nullptr;
    }

    // graph에 있는 값 노드가 machine을 비웠을 때 붙일 그래프의 상태 기계를 가리키는지다. 붙일
    // 그래프에 바로 놓이는 전이나 분기점의 조건과 전이 그래프 안이어야 한다.
    bool IsInTargetMachine(Guid graph) const noexcept {
        for (usize step = 0; step < context_.subgraphs.Size(); ++step) {
            const GraphPasteSubgraph* found = nullptr;
            for (const GraphPasteSubgraph& each : context_.subgraphs) {
                found = each.graph == graph ? &each : found;
            }

            if (found == nullptr) {
                return false;
            }

            if (found->role != nodegraph::GraphRole::Collapsed) {
                return found->role == nodegraph::GraphRole::DomainDefined &&
                       (found->domainRole == static_cast<uint32>(AnimationGraphRole::Condition) ||
                        found->domainRole == static_cast<uint32>(AnimationGraphRole::Transition)) &&
                       found->ownerGraph == context_.graph;
            }

            graph = found->ownerGraph;
        }

        return false;
    }

    // 글 속성을 out에 복사한다. 읽을 수 없으면 거짓이다. 컴파일이 진단한다.
    //
    // 오류: 할당 실패.
    Result<bool> ReadText(const GraphNode& node, const AnimationNodeType& type, StringView field,
                          String& out) const noexcept {
        auto reader = OpenAnimationNodeProperties(type, node.properties.bytes.View(), allocator_);
        auto read =
            reader ? reader.Value().ReadText(field) : Result<StringView>::Failure(reader.Error());
        if (!read) {
            return read.Error() == ErrorCode::OutOfMemory ? Result<bool>::Failure(read.Error())
                                                          : Result<bool>::Success(false);
        }

        auto copied = out.TryAssign(read.Value());
        return copied ? Result<bool>::Success(true) : Result<bool>::Failure(copied.Error());
    }

    Result<void> WriteText(GraphNode& node, StringView field, StringView text) const noexcept {
        Array<uint8> bytes(allocator_);
        if (auto written = WriteAnimationNodeText(node, *catalog_.Find(node.type), field, text,
                                                  allocator_, bytes);
            !written) {
            return written;
        }

        node.properties.bytes = Move(bytes);
        return Result<void>::Success();
    }

    const nodegraph::GraphDocument& document_;
    const AnimationGraphCatalog& catalog_;
    const GraphPasteContext& context_;
    Allocator& allocator_;
    Span<GraphNode> nodes_;
    Array<PastedName> names_;
    // 조각을 복사한 상태 기계에 그대로 붙일 때 그 상태 기계의 이름이다.
    String targetMachine_;
};

} // namespace animation_graph_schema_paste

Result<void>
AnimationGraphSchema::AdjustPastedNodes(const nodegraph::GraphReadView& view,
                                        const nodegraph::GraphPasteContext& context,
                                        nodegraph::GraphIdSource& source, Allocator& allocator,
                                        Span<nodegraph::GraphNode> nodes) const noexcept {
    (void)source;
    return animation_graph_schema_paste::PastedNames(view.Document(), catalog_, context, allocator,
                                                     nodes)
        .Run();
}

} // namespace rocks
