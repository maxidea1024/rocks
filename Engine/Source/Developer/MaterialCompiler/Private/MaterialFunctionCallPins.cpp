#include <MaterialCompiler/MaterialFunctionCallPins.h>

#include "Translation/MergeCollapsedGraphs.h"
#include "Translation/ReadFunctionSignature.h"

#include <Core/Containers/Array.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallInput.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallInput.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallOutput.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallOutput.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackInput.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphFlatten.h>
#include <NodeGraph/NodePropertyWriter.h>

// 함수 호출 노드의 핀 목록 쓰기와 LayerStack의 입력 모으기다(Docs/Design/MaterialEditor 9.2절
// MEN7a·15.9절).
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

// 함수 문서의 정렬된 입출력을 use에 넘긴다. 이름은 use 동안만 유효하다. 오류: 주 그래프가 없음
// NotFound, use의 오류, 할당 실패.
template <class Use>
Result<void> WithFunctionSignature(Allocator& allocator, NamePool& names,
                                   const MaterialNodeCatalog& catalog,
                                   const nodegraph::GraphDocument& function, Use&& use) noexcept {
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
    Array<nodegraph::FlattenProblem> problems(allocator);
    auto flattened =
        nodegraph::FlattenCollapsedGraphs(function, *source, names, flat, owners, problems);
    if (flattened && !problems.IsEmpty()) {
        // 입출력은 노드만 보고 읽는다. 펼치지 못해도 접힌 그래프 안의 핀이 빠지면 안 된다. 문제는
        // 번역이 진단한다.
        flattened = detail::MergeCollapsedGraphs(function, *source, names, flat);
    }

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
    return use(signature);
}

// inputs에 이름(대소문자 무시)과 종류가 같은 입력이 있는지다.
bool HasLayerStackInput(Span<const LayerStackInput> inputs, const LayerStackInput& input) noexcept {
    for (const LayerStackInput& other : inputs) {
        if (other.inputType == input.inputType && other.inputName == input.inputName) {
            return true;
        }
    }

    return false;
}

} // namespace

Result<void> WriteMaterialFunctionCallPins(Allocator& allocator, NamePool& names,
                                           const MaterialNodeCatalog& catalog,
                                           const nodegraph::GraphDocument& function,
                                           nodegraph::NodePropertyWriter& call) noexcept {
    return WithFunctionSignature(
        allocator, names, catalog, function,
        [&](const detail::FunctionSignature& signature) noexcept -> Result<void> {
            if (auto written =
                    WriteCallPins(allocator, "inputs", GeneratedType<FunctionCallInput>::Schema(),
                                  signature.inputs.View(), &WriteCallInput, call);
                !written) {
                return written;
            }

            return WriteCallPins(allocator, "outputs", GeneratedType<FunctionCallOutput>::Schema(),
                                 signature.outputs.View(), &WriteCallOutput, call);
        });
}

Result<void> CollectLayerStackInputs(Allocator& allocator, NamePool& names,
                                     const MaterialNodeCatalog& catalog,
                                     const nodegraph::GraphDocument& function,
                                     Array<LayerStackInput>& out) noexcept {
    const usize first = out.Size();
    Result<void> collected = WithFunctionSignature(
        allocator, names, catalog, function,
        [&](const detail::FunctionSignature& signature) noexcept -> Result<void> {
            for (const detail::FunctionSignaturePin& pin : signature.inputs) {
                // UE도 혼합의 위·아래 입력과 정적 값은 레이어 노드에서 받지 않는다.
                if (pin.relevance != BlendInputRelevance::General ||
                    pin.type == FunctionInputType::StaticBool) {
                    continue;
                }

                auto name = names.TryIntern(pin.name);
                if (!name) {
                    return Result<void>::Failure(name.Error());
                }

                const LayerStackInput input{.inputName = name.Value(), .inputType = pin.type};
                if (HasLayerStackInput(out.View(), input)) {
                    continue;
                }

                if (auto added = out.TryPushBack(input); !added) {
                    return added;
                }
            }

            return Result<void>::Success();
        });
    if (!collected) {
        // 처음 크기로 줄이는 것은 실패하지 않는다.
        (void)out.TryRemoveAt(first, out.Size() - first);
    }

    return collected;
}

} // namespace rocks::material
