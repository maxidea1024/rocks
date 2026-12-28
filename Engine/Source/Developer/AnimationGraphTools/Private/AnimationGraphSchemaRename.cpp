#include "AnimationGraphPlacement.h"
#include "AnimationValueRecord.h"

#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/AnimationPathName.h>
#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraphTools/AnimationGraphSchema.h>
#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>

// 화면에서 노드의 이름을 고친다(Docs/Design/AnimationGraph 16.3절). 이름의 규칙은 컴파일러와 같다.
namespace rocks {

namespace animation_graph_schema_rename {

using nodegraph::Graph;
using nodegraph::GraphCommandList;
using nodegraph::GraphDocument;
using nodegraph::GraphNode;
using nodegraph::NodeNameCheck;
using nodegraph::NodeNameIssue;

constexpr StringView NameField = "name";
constexpr StringView MachineField = "machine";
constexpr StringView StateField = "state";

// 상태 기계 그래프에서 이름을 함께 쓰는 종류다.
constexpr bool IsMachinePart(AnimationNodeKind kind) noexcept {
    return kind == AnimationNodeKind::State || kind == AnimationNodeKind::StateJunction ||
           kind == AnimationNodeKind::StateAlias;
}

constexpr bool CanRename(AnimationNodeKind kind) noexcept {
    return IsMachinePart(kind) || kind == AnimationNodeKind::StateMachine ||
           kind == AnimationNodeKind::SavePose || kind == AnimationNodeKind::CallGraph;
}

constexpr bool SharesNames(AnimationNodeKind left, AnimationNodeKind right) noexcept {
    return left == right || (IsMachinePart(left) && IsMachinePart(right));
}

bool IsNoneText(StringView text) noexcept {
    return NameTextEquals(text, StringView());
}

// 이름만 보고 정하는 규칙이다.
NodeNameCheck CheckText(AnimationNodeKind kind, StringView name) noexcept {
    if (name.ByteCount() > AnimationMaxNameBytes) {
        return {.issue = NodeNameIssue::TooLong};
    }

    if (IsNoneText(name)) {
        return {.issue = NodeNameIssue::Reserved};
    }

    const bool isInPath =
        kind == AnimationNodeKind::StateMachine || kind == AnimationNodeKind::CallGraph;
    if (isInPath && HasAnimationPathSeparator(name)) {
        return {.issue = NodeNameIssue::InvalidCharacter,
                .invalidCharacter = AnimationPathSeparator};
    }

    const bool isReserved =
        kind == AnimationNodeKind::CallGraph && NameTextEquals(name, AnimationPostProcessPathName);
    return {.issue = isReserved ? NodeNameIssue::Reserved : NodeNameIssue::None};
}

// 이름 하나를 고치는 동안 쓰는 것이다.
class Renamer {
public:
    Renamer(const GraphDocument& document, const AnimationGraphCatalog& catalog,
            Allocator& allocator, GraphCommandList& out) noexcept
        : document_(document), catalog_(catalog), allocator_(allocator), out_(out) {
    }

    // type인 node와 이름이 겹치면 안 되는 다른 노드 가운데 name인 것이 있는지다. onlyKind면 종류가
    // 같은 것만 본다. 읽을 수 없는 노드는 건너뛴다. 컴파일이 진단한다.
    Result<bool> HasOther(const Graph& graph, const GraphNode& node, const AnimationNodeType& type,
                          StringView name, bool onlyKind) noexcept {
        for (const Graph& each : document_.graphs) {
            if (IsMachinePart(type.kind) && &each != &graph) {
                continue;
            }

            for (const GraphNode& other : each.nodes) {
                const AnimationNodeType* otherType = catalog_.Find(other.type);
                if (otherType == nullptr || other.id == node.id ||
                    !(onlyKind ? otherType->kind == type.kind
                               : SharesNames(otherType->kind, type.kind))) {
                    continue;
                }

                auto matches = TextIs(other, *otherType, NameField, name);
                if (!matches || matches.Value()) {
                    return matches;
                }
            }
        }

        return Result<bool>::Success(false);
    }

    // node의 field를 text로 바꾸는 명령을 더한다.
    Result<void> SetText(Guid graph, const GraphNode& node, const AnimationNodeType& type,
                         StringView field, StringView text) noexcept {
        auto reader = OpenAnimationNodeProperties(type, node.properties.bytes.View(), allocator_);
        if (!reader) {
            return Result<void>::Failure(reader.Error());
        }

        nodegraph::NodePropertyWriter writer(allocator_, type.properties());
        const StringView changed[] = {field};
        if (auto copied = writer.CopyFieldsExcept(reader.Value(), changed); !copied) {
            return copied;
        }

        if (auto written = writer.WriteText(field, text); !written) {
            return written;
        }

        auto bytes = writer.Finish();
        return bytes ? out_.SetNodeProperties(graph, node.id, bytes.Value().View())
                     : Result<void>::Failure(bytes.Error());
    }

    // 저장한 pose old를 읽는 노드를 고친다.
    Result<void> RenamePoseReaders(StringView old, StringView name) noexcept {
        for (const Graph& graph : document_.graphs) {
            for (const GraphNode& node : graph.nodes) {
                const AnimationNodeType* type = catalog_.Find(node.type);
                if (type == nullptr || type->kind != AnimationNodeKind::UsePose) {
                    continue;
                }

                if (auto changed = ReplaceText(graph.id, node, *type, NameField, old, name);
                    !changed) {
                    return changed;
                }
            }
        }

        return Result<void>::Success();
    }

    // 상태 기계 old를 읽는 값 노드를 고친다.
    Result<void> RenameMachineReaders(StringView old, StringView name) noexcept {
        for (const Graph& graph : document_.graphs) {
            for (const GraphNode& node : graph.nodes) {
                const AnimationNodeType* type = catalog_.Find(node.type);
                if (type == nullptr || !ReadsAnimationStateMachine(type->key)) {
                    continue;
                }

                if (auto changed = ReplaceText(graph.id, node, *type, MachineField, old, name);
                    !changed) {
                    return changed;
                }
            }
        }

        return Result<void>::Success();
    }

    // machine 그래프의 상태 old를 읽는 값 노드를 고친다.
    Result<void> RenameStateReaders(const Graph& machine, StringView old,
                                    StringView name) noexcept {
        String machineName(allocator_);
        if (auto read = ReadMachineName(machine, machineName); !read) {
            return read;
        }

        for (const Graph& graph : document_.graphs) {
            const bool isInside = EnclosingMachine(graph) == &machine;
            for (const GraphNode& node : graph.nodes) {
                const AnimationNodeType* type = catalog_.Find(node.type);
                if (type == nullptr || !ReadsAnimationState(type->key)) {
                    continue;
                }

                // 비어 있으면 그 노드를 둘러싼 상태 기계다.
                auto reads = TextIs(node, *type, MachineField, StringView());
                if (reads && reads.Value()) {
                    reads = Result<bool>::Success(isInside);
                } else if (reads && !IsNoneText(machineName.View())) {
                    reads = TextIs(node, *type, MachineField, machineName.View());
                }

                if (!reads) {
                    return Result<void>::Failure(reads.Error());
                }

                if (!reads.Value()) {
                    continue;
                }

                if (auto changed = ReplaceText(graph.id, node, *type, StateField, old, name);
                    !changed) {
                    return changed;
                }
            }
        }

        return Result<void>::Success();
    }

private:
    // field의 글이 같은 이름인지다. 읽을 수 없으면 거짓이다. 오류: 할당 실패.
    Result<bool> TextIs(const GraphNode& node, const AnimationNodeType& type, StringView field,
                        StringView text) noexcept {
        auto reader = OpenAnimationNodeProperties(type, node.properties.bytes.View(), allocator_);
        auto read =
            reader ? reader.Value().ReadText(field) : Result<StringView>::Failure(reader.Error());
        if (!read && read.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(read.Error());
        }

        return Result<bool>::Success(read && NameTextEquals(read.Value(), text));
    }

    Result<void> ReplaceText(Guid graph, const GraphNode& node, const AnimationNodeType& type,
                             StringView field, StringView old, StringView name) noexcept {
        auto matches = TextIs(node, type, field, old);
        if (!matches) {
            return Result<void>::Failure(matches.Error());
        }

        return matches.Value() ? SetText(graph, node, type, field, name) : Result<void>::Success();
    }

    // graph의 값 노드가 machine을 비웠을 때 가리키는 상태 기계 그래프다. 조건이나 전이 그래프 안이
    // 아니면 nullptr이다.
    const Graph* EnclosingMachine(const Graph& graph) const noexcept {
        const Graph* context = nodegraph::FindContextGraph(document_, graph);
        const Optional<AnimationGraphRole> role =
            context != nullptr ? AnimationRoleOf(*context) : Optional<AnimationGraphRole>();
        const bool isInMachine = role && (*role == AnimationGraphRole::Condition ||
                                          *role == AnimationGraphRole::Transition);
        return isInMachine ? nodegraph::FindOwnerGraph(document_, *context) : nullptr;
    }

    // machine 그래프를 가진 노드의 이름이다. 값 노드가 이름으로 찾을 수 없으면 비운다: 이름이
    // 없거나, 읽을 수 없거나, 다른 상태 기계와 겹친다.
    Result<void> ReadMachineName(const Graph& machine, String& out) noexcept {
        const Graph* parent = nodegraph::FindOwnerGraph(document_, machine);
        for (usize index = 0; parent != nullptr && index < parent->nodes.Size(); ++index) {
            const GraphNode& node = parent->nodes[index];
            const AnimationNodeType* type = catalog_.Find(node.type);
            if (!(node.id == machine.ownerNode) || type == nullptr ||
                type->kind != AnimationNodeKind::StateMachine) {
                continue;
            }

            auto read = ReadAnimationNodeName(node, *type, allocator_);
            if (!read) {
                return read.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(read.Error())
                                                              : Result<void>::Success();
            }

            auto isShared = HasOther(*parent, node, *type, read.Value(), true);
            if (!isShared) {
                return Result<void>::Failure(isShared.Error());
            }

            return isShared.Value() ? Result<void>::Success() : out.TryAssign(read.Value());
        }

        return Result<void>::Success();
    }

    const GraphDocument& document_;
    const AnimationGraphCatalog& catalog_;
    Allocator& allocator_;
    GraphCommandList& out_;
};

} // namespace animation_graph_schema_rename

Result<bool> AnimationGraphSchema::ReadNodeName(const nodegraph::GraphReadView& view,
                                                const nodegraph::GraphNode& node,
                                                Allocator& allocator, String& out) const noexcept {
    (void)view;
    const AnimationNodeType* type = catalog_.Find(node.type);
    if (type == nullptr || !animation_graph_schema_rename::CanRename(type->kind)) {
        return Result<bool>::Success(false);
    }

    auto read = ReadAnimationNodeName(node, *type, allocator);
    if (!read) {
        // 읽을 수 없는 속성은 고쳐 쓸 수도 없다. 컴파일이 진단한다.
        return read.Error() == ErrorCode::OutOfMemory ? Result<bool>::Failure(read.Error())
                                                      : Result<bool>::Success(false);
    }

    auto copied = out.TryAssign(read.Value());
    return copied ? Result<bool>::Success(true) : Result<bool>::Failure(copied.Error());
}

Result<nodegraph::NodeNameCheck> AnimationGraphSchema::BuildNodeRename(
    const nodegraph::GraphReadView& view, const nodegraph::Graph& graph,
    const nodegraph::GraphNode& node, StringView name, Allocator& allocator,
    nodegraph::GraphCommandList& out) const noexcept {
    using namespace animation_graph_schema_rename;
    using Checked = Result<NodeNameCheck>;
    const AnimationNodeType* type = catalog_.Find(node.type);
    if (type == nullptr || !CanRename(type->kind)) {
        return Checked::Failure(ErrorCode::Unsupported);
    }

    const NodeNameCheck text = CheckText(type->kind, name);
    if (!text.IsValid()) {
        return Checked::Success(text);
    }

    Renamer renamer(view.Document(), catalog_, allocator, out);
    auto taken = renamer.HasOther(graph, node, *type, name, false);
    if (!taken) {
        return Checked::Failure(taken.Error());
    }

    if (taken.Value()) {
        return Checked::Success(NodeNameCheck{.issue = NodeNameIssue::Taken});
    }

    auto old = ReadAnimationNodeName(node, *type, allocator);
    if (!old) {
        return Checked::Failure(old.Error());
    }

    // 같은 이름이 또 있으면 읽는 노드가 어느 것을 가리키는지 알 수 없다.
    auto isShared = renamer.HasOther(graph, node, *type, old.Value(), true);
    if (!isShared) {
        return Checked::Failure(isShared.Error());
    }

    Result<void> built = renamer.SetText(graph.id, node, *type, NameField, name);
    if (built && !isShared.Value() && !IsNoneText(old.Value())) {
        switch (type->kind) {
        case AnimationNodeKind::SavePose:
            built = renamer.RenamePoseReaders(old.Value(), name);
            break;
        case AnimationNodeKind::StateMachine:
            built = renamer.RenameMachineReaders(old.Value(), name);
            break;
        case AnimationNodeKind::State:
            built = renamer.RenameStateReaders(graph, old.Value(), name);
            break;
        default:
            // 이름으로 가리키는 노드가 없다.
            break;
        }
    }

    return built ? Checked::Success(NodeNameCheck{}) : Checked::Failure(built.Error());
}

} // namespace rocks
