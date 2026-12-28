#include "AnimationNodeNames.h"
#include "AnimationValueRecord.h"

#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/AnimationPinType.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraphTools/AnimationGraphMemberEdits.h>
#include <AnimationGraphTools/AnimationGraphMembers.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraph/UniqueNodeName.h>

namespace rocks {

namespace animation_graph_member_edits {

using nodegraph::Graph;
using nodegraph::GraphNode;
using nodegraph::NodeNameCheck;
using nodegraph::NodeNameIssue;
using Checked = Result<NodeNameCheck>;

// 이름을 바꾸는 멤버다. 자기 이름과는 겹쳐도 된다.
struct Self {
    // 파라미터의 번호다. 파라미터가 아니면 IndexNone이다.
    usize parameter = IndexNone;
    // 입력 pose다. 아니면 nullptr이다.
    const GraphNode* node = nullptr;
};

// text가 self가 아닌 멤버의 이름인지다.
Result<bool> IsTaken(const AnimationGraphMemberContext& context, const Self& self,
                     StringView text) noexcept {
    auto name = context.names.TryIntern(text);
    if (!name) {
        return Result<bool>::Failure(name.Error());
    }

    for (usize index = 0; index < context.parameters.Size(); ++index) {
        if (index != self.parameter && context.parameters[index].name == name.Value()) {
            return Result<bool>::Success(true);
        }
    }

    for (const Graph& graph : context.document.graphs) {
        for (const GraphNode& node : graph.nodes) {
            const AnimationNodeType* type = context.catalog.Find(node.type);
            if (&node == self.node || type == nullptr ||
                type->kind != AnimationNodeKind::InputPose) {
                continue;
            }

            auto matches =
                IsAnimationNodeText(node, *type, AnimationNodeNameField, text, context.allocator);
            if (!matches || matches.Value()) {
                return matches;
            }
        }
    }

    return Result<bool>::Success(false);
}

// 자른 글 text를 본다. current는 지금 이름이다.
Checked CheckName(const AnimationGraphMemberContext& context, const Self& self, StringView current,
                  StringView text) noexcept {
    if (text.IsEmpty()) {
        return Checked::Success(NodeNameCheck{.issue = NodeNameIssue::Empty});
    }

    // 이미 있는 이름은 고치지 않는 한 받는다. 문제는 컴파일이 진단한다.
    if (text == current) {
        return Checked::Success(NodeNameCheck{});
    }

    const NodeNameCheck check = CheckAnimationNameText(text, true);
    if (!check.IsValid()) {
        return Checked::Success(check);
    }

    auto taken = IsTaken(context, self, text);
    if (!taken) {
        return Checked::Failure(taken.Error());
    }

    return Checked::Success(
        NodeNameCheck{.issue = taken.Value() ? NodeNameIssue::Taken : NodeNameIssue::None});
}

// 파라미터의 이름을 out에 복사한다. 이름이 없으면 비운다.
Result<void> CopyParameterName(const AnimationGraphMemberContext& context, usize index,
                               String& out) noexcept {
    const Name name = context.parameters[index].name;
    if (name.IsNone()) {
        out.Clear();
        return Result<void>::Success();
    }

    auto text = context.names.Acquire(name);
    return text ? out.TryAssign(text.Value().View()) : Result<void>::Failure(text.Error());
}

bool IsSharedParameterName(Span<const AnimationGraphParameter> parameters, usize index) noexcept {
    for (usize other = 0; other < parameters.Size(); ++other) {
        if (other != index && parameters[other].name == parameters[index].name) {
            return true;
        }
    }

    return false;
}

// 값을 type으로 내는 파라미터 노드다. 없으면 nullptr이다.
const AnimationNodeType* FindParameterType(const AnimationNodeRegistry& nodes,
                                           AnimationValueType type) noexcept {
    for (const RegisteredAnimationNode& node : nodes.Nodes()) {
        if (node.type.kind != AnimationNodeKind::Parameter) {
            continue;
        }

        for (const AnimationNodePin& pin : node.type.pins) {
            if (pin.type == ToAnimationPinType(type)) {
                return &node.type;
            }
        }
    }

    return nullptr;
}

// 이름만 정한 type 노드를 만든다.
Result<void> MakeNamedNode(const AnimationGraphMemberContext& context,
                           const AnimationNodeType* type, StringView name,
                           AnimationGraphNewNode& out) noexcept {
    if (type == nullptr || type->properties == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const Name documentType = context.catalog.FindName(type->key);
    if (documentType.IsNone()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    nodegraph::NodePropertyWriter writer(context.allocator, type->properties());
    if (auto written = writer.WriteText(AnimationNodeNameField, name); !written) {
        return written;
    }

    auto bytes = writer.Finish();
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    out.type = documentType;
    out.properties = Move(bytes.Value());
    return Result<void>::Success();
}

} // namespace animation_graph_member_edits

Result<nodegraph::NodeNameCheck>
CheckAnimationParameterName(const AnimationGraphMemberContext& context, usize index,
                            StringView text) noexcept {
    using namespace animation_graph_member_edits;
    if (index != IndexNone && index >= context.parameters.Size()) {
        return Checked::Failure(ErrorCode::InvalidArgument);
    }

    String current(context.allocator);
    if (index != IndexNone) {
        if (auto copied = CopyParameterName(context, index, current); !copied) {
            return Checked::Failure(copied.Error());
        }
    }

    return CheckName(context, Self{.parameter = index}, current.View(), text.TrimAscii());
}

Result<nodegraph::NodeNameCheck>
BuildAnimationParameterRename(const AnimationGraphMemberContext& context, usize index,
                              StringView text, nodegraph::GraphCommandList& out) noexcept {
    using namespace animation_graph_member_edits;
    if (index >= context.parameters.Size()) {
        return Checked::Failure(ErrorCode::InvalidArgument);
    }

    auto check = CheckAnimationParameterName(context, index, text);
    if (!check || !check.Value().IsValid()) {
        return check;
    }

    String current(context.allocator);
    if (auto copied = CopyParameterName(context, index, current); !copied) {
        return Checked::Failure(copied.Error());
    }

    const StringView name = text.TrimAscii();
    if (current.IsEmpty() || name == current.View() ||
        IsSharedParameterName(context.parameters, index)) {
        return check;
    }

    for (const Graph& graph : context.document.graphs) {
        for (const GraphNode& node : graph.nodes) {
            const AnimationNodeType* type = context.catalog.Find(node.type);
            if (type == nullptr || type->kind != AnimationNodeKind::Parameter) {
                continue;
            }

            auto reads = IsAnimationNodeText(node, *type, AnimationNodeNameField, current.View(),
                                             context.allocator);
            if (!reads) {
                return Checked::Failure(reads.Error());
            }

            if (!reads.Value()) {
                continue;
            }

            if (auto renamed = SetAnimationNodeText(graph.id, node, *type, AnimationNodeNameField,
                                                    name, context.allocator, out);
                !renamed) {
                return Checked::Failure(renamed.Error());
            }
        }
    }

    return check;
}

Result<nodegraph::NodeNameCheck>
BuildAnimationInputPoseRename(const AnimationGraphMemberContext& context, Guid graph, Guid node,
                              StringView text, nodegraph::GraphCommandList& out) noexcept {
    using namespace animation_graph_member_edits;
    const GraphNode* found = nullptr;
    for (const Graph& each : context.document.graphs) {
        for (usize index = 0; each.id == graph && index < each.nodes.Size(); ++index) {
            if (each.nodes[index].id == node) {
                found = &each.nodes[index];
            }
        }
    }

    if (found == nullptr) {
        return Checked::Failure(ErrorCode::NotFound);
    }

    const AnimationNodeType* type = context.catalog.Find(found->type);
    if (type == nullptr || type->kind != AnimationNodeKind::InputPose) {
        return Checked::Failure(ErrorCode::Unsupported);
    }

    auto current = ReadAnimationNodeName(*found, *type, context.allocator);
    if (!current) {
        return Checked::Failure(current.Error());
    }

    const StringView name = text.TrimAscii();
    auto check = CheckName(context, Self{.node = found}, current.Value(), name);
    if (!check || !check.Value().IsValid() || name == current.Value()) {
        return check;
    }

    auto renamed = SetAnimationNodeText(graph, *found, *type, AnimationNodeNameField, name,
                                        context.allocator, out);
    return renamed ? Move(check) : Checked::Failure(renamed.Error());
}

Result<void> MakeAnimationMemberName(const AnimationGraphMemberContext& context, StringView base,
                                     StringBuilder<>& out) noexcept {
    using namespace animation_graph_member_edits;
    out.Clear();
    if (!CheckAnimationNameText(base, true).IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<String> names(context.allocator);
    for (usize index = 0; index < context.parameters.Size(); ++index) {
        String name(context.allocator);
        if (auto copied = CopyParameterName(context, index, name); !copied) {
            return copied;
        }

        if (auto pushed = names.TryPushBack(Move(name)); !pushed) {
            return pushed;
        }
    }

    if (auto collected = CollectAnimationNodeNames(context.document, AnimationNodeKind::InputPose,
                                                   context.catalog, context.allocator, names);
        !collected) {
        return collected;
    }

    if (auto made = nodegraph::MakeUniqueNodeName(names.View(), base, out); !made) {
        return made;
    }

    // 번호를 붙여 길이를 넘을 수 있다.
    return CheckAnimationNameText(out.View(), true).IsValid()
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> MakeAnimationParameterNode(const AnimationGraphMemberContext& context,
                                        const AnimationGraphParameter& parameter,
                                        AnimationGraphNewNode& out) noexcept {
    using namespace animation_graph_member_edits;
    const AnimationNodeType* type = FindParameterType(context.catalog.Nodes(), parameter.type);
    if (parameter.name.IsNone()) {
        return MakeNamedNode(context, type, StringView(), out);
    }

    auto name = context.names.Acquire(parameter.name);
    return name ? MakeNamedNode(context, type, name.Value().View(), out)
                : Result<void>::Failure(name.Error());
}

Result<void> MakeAnimationInputPoseNode(const AnimationGraphMemberContext& context,
                                        AnimationGraphNewNode& out) noexcept {
    using namespace animation_graph_member_edits;
    StringBuilder<> name(context.allocator);
    if (auto made = MakeAnimationMemberName(context, NewAnimationInputPoseName, name); !made) {
        return made;
    }

    const RegisteredAnimationNode* node = context.catalog.Nodes().Find(AnimationInputPoseNodeKey);
    return MakeNamedNode(context, node != nullptr ? &node->type : nullptr, name.View(), out);
}

} // namespace rocks
