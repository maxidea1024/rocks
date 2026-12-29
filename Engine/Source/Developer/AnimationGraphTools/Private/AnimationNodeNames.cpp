#include "AnimationNodeNames.h"

#include "AnimationValueRecord.h"

#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/AnimationPathName.h>
#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <Core/Text/Name.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>

namespace rocks {

nodegraph::NodeNameCheck CheckAnimationNameText(StringView name, bool isInPath) noexcept {
    using nodegraph::NodeNameCheck;
    using nodegraph::NodeNameIssue;
    if (name.ByteCount() > AnimationMaxNameBytes) {
        return NodeNameCheck{.issue = NodeNameIssue::TooLong};
    }

    // 글이 "None"이어도 빈 이름이다.
    if (NameTextEquals(name, StringView())) {
        return NodeNameCheck{.issue = NodeNameIssue::Reserved};
    }

    if (isInPath && HasAnimationPathSeparator(name)) {
        return NodeNameCheck{.issue = NodeNameIssue::InvalidCharacter,
                             .invalidCharacter = AnimationPathSeparator};
    }

    return NodeNameCheck{};
}

Result<bool> IsAnimationNodeText(const nodegraph::GraphNode& node, const AnimationNodeType& type,
                                 StringView field, StringView text, Allocator& allocator) noexcept {
    auto reader = OpenAnimationNodeProperties(type, node.properties.bytes.View(), allocator);
    auto read =
        reader ? reader.Value().ReadText(field) : Result<StringView>::Failure(reader.Error());
    if (!read && read.Error() == ErrorCode::OutOfMemory) {
        return Result<bool>::Failure(read.Error());
    }

    return Result<bool>::Success(read && NameTextEquals(read.Value(), text));
}

Result<void> WriteAnimationNodeText(const nodegraph::GraphNode& node, const AnimationNodeType& type,
                                    StringView field, StringView text, Allocator& allocator,
                                    Array<uint8>& out) noexcept {
    auto reader = OpenAnimationNodeProperties(type, node.properties.bytes.View(), allocator);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    nodegraph::NodePropertyWriter writer(allocator, type.properties());
    const StringView changed[] = {field};
    if (auto copied = writer.CopyFieldsExcept(reader.Value(), changed); !copied) {
        return copied;
    }

    if (auto written = writer.WriteText(field, text); !written) {
        return written;
    }

    auto bytes = writer.Finish();
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    out.Clear();
    return out.TryAppend(bytes.Value().View());
}

Result<void> SetAnimationNodeText(Guid graph, const nodegraph::GraphNode& node,
                                  const AnimationNodeType& type, StringView field, StringView text,
                                  Allocator& allocator, nodegraph::GraphCommandList& out) noexcept {
    Array<uint8> bytes(allocator);
    auto written = WriteAnimationNodeText(node, type, field, text, allocator, bytes);
    if (!written) {
        return written;
    }

    return out.SetNodeProperties(graph, node.id, bytes.View());
}

Result<bool> HasOtherAnimationNodeName(const nodegraph::GraphDocument& document,
                                       const AnimationGraphCatalog& catalog,
                                       const nodegraph::Graph& graph,
                                       const nodegraph::GraphNode& node,
                                       const AnimationNodeType& type, StringView name,
                                       bool isSameKindOnly, Allocator& allocator) noexcept {
    for (const nodegraph::Graph& each : document.graphs) {
        if (IsAnimationMachinePart(type.kind) && &each != &graph) {
            continue;
        }

        for (const nodegraph::GraphNode& other : each.nodes) {
            const AnimationNodeType* otherType = catalog.Find(other.type);
            if (otherType == nullptr || other.id == node.id ||
                !(isSameKindOnly ? otherType->kind == type.kind
                                 : SharesAnimationName(otherType->kind, type.kind))) {
                continue;
            }

            auto matches =
                IsAnimationNodeText(other, *otherType, AnimationNodeNameField, name, allocator);
            if (!matches || matches.Value()) {
                return matches;
            }
        }
    }

    return Result<bool>::Success(false);
}

Result<void> ReadAnimationMachineName(const nodegraph::GraphDocument& document,
                                      const AnimationGraphCatalog& catalog,
                                      const nodegraph::Graph& machine, Allocator& allocator,
                                      String& out) noexcept {
    out.Clear();
    const nodegraph::Graph* parent = nodegraph::FindOwnerGraph(document, machine);
    if (parent == nullptr) {
        return Result<void>::Success();
    }

    for (const nodegraph::GraphNode& node : parent->nodes) {
        const AnimationNodeType* type = catalog.Find(node.type);
        if (!(node.id == machine.ownerNode) || type == nullptr ||
            type->kind != AnimationNodeKind::StateMachine) {
            continue;
        }

        auto read = ReadAnimationNodeName(node, *type, allocator);
        if (!read) {
            return read.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(read.Error())
                                                          : Result<void>::Success();
        }

        auto isShared = HasOtherAnimationNodeName(document, catalog, *parent, node, *type,
                                                  read.Value(), true, allocator);
        if (!isShared) {
            return Result<void>::Failure(isShared.Error());
        }

        return isShared.Value() ? Result<void>::Success() : out.TryAssign(read.Value());
    }

    return Result<void>::Success();
}

Result<void> CollectAnimationNodeNamesIn(const nodegraph::Graph& graph, AnimationNodeKind kind,
                                         const AnimationGraphCatalog& catalog, Allocator& allocator,
                                         Array<String>& out) noexcept {
    for (const nodegraph::GraphNode& node : graph.nodes) {
        const AnimationNodeType* type = catalog.Find(node.type);
        if (type == nullptr || !SharesAnimationName(type->kind, kind)) {
            continue;
        }

        auto read = ReadAnimationNodeName(node, *type, allocator);
        if (!read && read.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(read.Error());
        }

        if (!read || read.Value().IsEmpty()) {
            continue;
        }

        String name(allocator);
        if (auto assigned = name.TryAppend(read.Value()); !assigned) {
            return assigned;
        }

        if (auto pushed = out.TryPushBack(Move(name)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> CollectAnimationNodeNames(const nodegraph::GraphDocument& document,
                                       AnimationNodeKind kind, const AnimationGraphCatalog& catalog,
                                       Allocator& allocator, Array<String>& out) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        if (auto collected = CollectAnimationNodeNamesIn(graph, kind, catalog, allocator, out);
            !collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
