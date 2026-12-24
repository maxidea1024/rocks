#include <MaterialCompiler/MaterialFunctionCallPins.h>

#include "Translation/ReadFunctionSignature.h"

#include <Core/Containers/Array.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallInput.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallInput.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallOutput.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallOutput.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphFlatten.h>
#include <NodeGraph/NodePropertyWriter.h>

// 함수 호출 노드의 핀 목록 쓰기다(Docs/Design/MaterialEditor 9.2절 MEN7a).
namespace rocks::material {

namespace {

// 입력 하나의 Record다.
Result<Array<uint8>> WriteCallInput(Allocator& allocator,
                                    const detail::FunctionSignaturePin& pin) noexcept {
    nodegraph::NodePropertyWriter writer(allocator, GeneratedType<FunctionCallInput>::Schema());
    if (auto written = writer.WriteGuid("id", pin.id); !written) {
        return Result<Array<uint8>>::Failure(written.Error());
    }

    if (auto written = writer.WriteText("inputName", pin.name); !written) {
        return Result<Array<uint8>>::Failure(written.Error());
    }

    if (auto written = writer.WriteEnum("inputType", pin.type); !written) {
        return Result<Array<uint8>>::Failure(written.Error());
    }

    if (auto written = writer.WriteBool("usePreviewValueAsDefault", pin.usePreviewValueAsDefault);
        !written) {
        return Result<Array<uint8>>::Failure(written.Error());
    }

    return writer.Finish();
}

// 출력 하나의 Record다.
Result<Array<uint8>> WriteCallOutput(Allocator& allocator,
                                     const detail::FunctionSignaturePin& pin) noexcept {
    nodegraph::NodePropertyWriter writer(allocator, GeneratedType<FunctionCallOutput>::Schema());
    if (auto written = writer.WriteGuid("id", pin.id); !written) {
        return Result<Array<uint8>>::Failure(written.Error());
    }

    if (auto written = writer.WriteText("outputName", pin.name); !written) {
        return Result<Array<uint8>>::Failure(written.Error());
    }

    return writer.Finish();
}

using WriteCallPin = Result<Array<uint8>> (*)(Allocator&,
                                              const detail::FunctionSignaturePin&) noexcept;

Result<void> WriteCallPins(Allocator& allocator, StringView field, const TypeSchema& element,
                           Span<const detail::FunctionSignaturePin> pins, WriteCallPin write,
                           nodegraph::NodePropertyWriter& call) noexcept {
    Array<Array<uint8>> records(allocator);
    for (const detail::FunctionSignaturePin& pin : pins) {
        auto record = write(allocator, pin);
        if (!record) {
            return Result<void>::Failure(record.Error());
        }

        if (auto added = records.TryPushBack(Move(record.Value())); !added) {
            return added;
        }
    }

    return call.WriteRecordArray(field, element, records.View());
}

} // namespace

Result<void> WriteMaterialFunctionCallPins(Allocator& allocator, NamePool& names,
                                           const MaterialNodeCatalog& catalog,
                                           const nodegraph::GraphDocument& function,
                                           nodegraph::NodePropertyWriter& call) noexcept {
    const nodegraph::Graph* source = nullptr;
    for (const nodegraph::Graph& graph : function.graphs) {
        if (graph.id == function.mainGraph) {
            source = &graph;
        }
    }

    if (source == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    nodegraph::Graph flat(allocator);
    Array<nodegraph::FlattenedNodeOwner> owners(allocator);
    nodegraph::FlattenProblem problem;
    auto flattened =
        nodegraph::FlattenCollapsedGraphs(function, *source, names, flat, owners, problem);
    if (!flattened) {
        return Result<void>::Failure(flattened.Error());
    }

    if (flattened.Value()) {
        source = &flat;
    }

    detail::FunctionSignature signature(allocator);
    if (auto read = detail::ReadFunctionSignaturePins(names, catalog, *source, signature); !read) {
        return read;
    }

    detail::SortFunctionSignature(signature);
    if (auto written =
            WriteCallPins(allocator, "inputs", GeneratedType<FunctionCallInput>::Schema(),
                          signature.inputs.View(), &WriteCallInput, call);
        !written) {
        return written;
    }

    return WriteCallPins(allocator, "outputs", GeneratedType<FunctionCallOutput>::Schema(),
                         signature.outputs.View(), &WriteCallOutput, call);
}

} // namespace rocks::material
