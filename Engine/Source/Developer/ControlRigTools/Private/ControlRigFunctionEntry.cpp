#include <ControlRigTools/ControlRigFunctionEntry.h>

#include <ControlRig/RigNodeRegistry.h>
#include <ControlRigTools/ControlRigCatalog.h>
#include <ControlRigTools/ControlRigFunctionInputProperties.generated.h>
#include <Core/Algorithms.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks {

namespace {

// nodes는 채워져 있다. 오류: 속성의 오류, 할당 실패.
Result<void> ReadEntry(Allocator& allocator, ControlRigFunctionEntry& entry) noexcept {
    auto opened = OpenRigNodeProperties(GeneratedType<ControlRigFunctionInputProperties>::Schema(),
                                        entry.nodes.input->properties.bytes.View(), allocator);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    nodegraph::NodePropertyReader& properties = opened.Value();
    struct TextField {
        StringView field;
        StringView* value;
    };

    const TextField texts[] = {{"name", &entry.name},
                               {"category", &entry.category},
                               {"keywords", &entry.keywords},
                               {"tooltip", &entry.tooltip}};
    for (const TextField& text : texts) {
        auto read = properties.ReadText(text.field);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        *text.value = read.Value();
    }

    auto isPublic = properties.ReadBool("isPublic", false);
    auto isPure = properties.ReadBool("isPure", false);
    if (!isPublic || !isPure) {
        return Result<void>::Failure(!isPublic ? isPublic.Error() : isPure.Error());
    }

    entry.isPublic = isPublic.Value();
    entry.isPure = isPure.Value();
    return Result<void>::Success();
}

} // namespace

Result<void> CollectControlRigFunctions(const nodegraph::GraphDocument& document,
                                        const ControlRigCatalog& catalog,
                                        Array<ControlRigFunctionEntry>& out) noexcept {
    out.Clear();
    for (const nodegraph::Graph& graph : document.graphs) {
        ControlRigFunctionEntry entry;
        entry.nodes = FindControlRigFunction(document, graph.id, catalog);
        if (!entry.nodes.isValid) {
            continue;
        }

        if (auto read = ReadEntry(out.GetAllocator(), entry); !read) {
            if (read.Error() == ErrorCode::OutOfMemory) {
                return read;
            }

            continue;
        }

        if (auto added = out.TryPushBack(entry); !added) {
            return added;
        }
    }

    algo::Sort(out.View(), [](const ControlRigFunctionEntry& left,
                              const ControlRigFunctionEntry& right) noexcept {
        const int32 order = nodegraph::CompareNameText(left.name, right.name);
        return order != 0 ? order < 0 : GuidLess(left.nodes.graph->id, right.nodes.graph->id);
    });
    return Result<void>::Success();
}

} // namespace rocks
