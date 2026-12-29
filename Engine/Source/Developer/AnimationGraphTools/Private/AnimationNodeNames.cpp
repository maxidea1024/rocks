#include "AnimationNodeNames.h"

#include "AnimationValueRecord.h"

#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/AnimationPathName.h>
#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <Core/Text/Name.h>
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

Result<void> SetAnimationNodeText(Guid graph, const nodegraph::GraphNode& node,
                                  const AnimationNodeType& type, StringView field, StringView text,
                                  Allocator& allocator, nodegraph::GraphCommandList& out) noexcept {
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
    return bytes ? out.SetNodeProperties(graph, node.id, bytes.Value().View())
                 : Result<void>::Failure(bytes.Error());
}

Result<void> CollectAnimationNodeNames(const nodegraph::GraphDocument& document,
                                       AnimationNodeKind kind, const AnimationGraphCatalog& catalog,
                                       Allocator& allocator, Array<String>& out) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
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
    }

    return Result<void>::Success();
}

} // namespace rocks
