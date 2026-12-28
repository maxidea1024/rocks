#include <ControlRig/RigNodeRegistry.h>
#include <ControlRigTools/ControlRigCallFunctionProperties.generated.h>
#include <ControlRigTools/ControlRigCatalog.h>
#include <ControlRigTools/ControlRigFunctionInputProperties.generated.h>
#include <ControlRigTools/ControlRigFunctionNodes.h>
#include <ControlRigTools/ControlRigFunctionOutputProperties.generated.h>
#include <ControlRigTools/ControlRigNodeKeys.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>

namespace rocks {

ControlRigFunctionNodes FindControlRigFunction(const nodegraph::GraphDocument& document,
                                               Guid function,
                                               const ControlRigCatalog& catalog) noexcept {
    ControlRigFunctionNodes found;
    for (const nodegraph::Graph& graph : document.graphs) {
        if (graph.id == function && IsControlRigFunction(graph)) {
            found.graph = &graph;
        }
    }

    if (found.graph == nullptr) {
        return found;
    }

    uint32 inputs = 0;
    uint32 outputs = 0;
    const Name inputType = catalog.FindName(ControlRigFunctionInputNodeKey);
    const Name outputType = catalog.FindName(ControlRigFunctionOutputNodeKey);
    for (const nodegraph::GraphNode& node : found.graph->nodes) {
        if (node.type == inputType) {
            found.input = &node;
            ++inputs;
        } else if (node.type == outputType) {
            found.output = &node;
            ++outputs;
        }
    }

    found.isValid = inputs == 1 && outputs <= 1;
    return found;
}

Result<Array<uint8>> RefreshControlRigFunctionCall(Span<const uint8> call,
                                                   const ControlRigFunctionNodes& function,
                                                   Allocator& allocator) noexcept {
    using Refreshed = Result<Array<uint8>>;
    const TypeSchema& schema = GeneratedType<ControlRigCallFunctionProperties>::Schema();
    auto old = OpenRigNodeProperties(schema, call, allocator);
    auto input = OpenRigNodeProperties(GeneratedType<ControlRigFunctionInputProperties>::Schema(),
                                       function.input->properties.bytes.View(), allocator);
    if (!old || !input) {
        return Refreshed::Failure(!old ? old.Error() : input.Error());
    }

    nodegraph::NodePropertyWriter writer(allocator, schema);
    constexpr StringView Taken[] = {"name", "isPure", "inputs", "outputs"};
    if (auto copied = writer.CopyFieldsExcept(old.Value(), Taken); !copied) {
        return Refreshed::Failure(copied.Error());
    }

    // 이름과 형이 같은 필드는 name, isPure, inputs다.
    if (auto copied = writer.CopyMatchingFields(input.Value(), Span<const StringView>()); !copied) {
        return Refreshed::Failure(copied.Error());
    }

    if (function.output == nullptr) {
        return writer.Finish();
    }

    auto output = OpenRigNodeProperties(GeneratedType<ControlRigFunctionOutputProperties>::Schema(),
                                        function.output->properties.bytes.View(), allocator);
    if (!output) {
        return Refreshed::Failure(output.Error());
    }

    // isPure는 시작 노드의 것을 쓴다. 둘이 다른 함수는 컴파일이 진단한다.
    constexpr StringView Kept[] = {"isPure"};
    if (auto copied = writer.CopyMatchingFields(output.Value(), Kept); !copied) {
        return Refreshed::Failure(copied.Error());
    }

    return writer.Finish();
}

Result<Array<uint8>> WriteControlRigFunctionCall(Guid rig, const ControlRigFunctionNodes& function,
                                                 Allocator& allocator) noexcept {
    using Written = Result<Array<uint8>>;
    nodegraph::NodePropertyWriter writer(allocator,
                                         GeneratedType<ControlRigCallFunctionProperties>::Schema());
    if (auto written = writer.WriteGuid("rig", rig); !written) {
        return Written::Failure(written.Error());
    }

    if (auto written = writer.WriteGuid("function", function.graph->id); !written) {
        return Written::Failure(written.Error());
    }

    auto call = writer.Finish();
    return call ? RefreshControlRigFunctionCall(call.Value().View(), function, allocator)
                : Move(call);
}

} // namespace rocks
