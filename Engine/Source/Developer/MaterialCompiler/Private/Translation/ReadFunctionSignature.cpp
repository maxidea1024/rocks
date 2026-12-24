#include "ReadFunctionSignature.h"

#include "FunctionNodeNames.h"

#include <Core/Memory/SystemAllocator.h>
#include <MaterialSchema/MaterialGuidPinKey.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks::material::detail {

namespace {

// 정렬 순(sortPriority 오름차순, 같으면 그래프 노드 순)으로 고친다(안정 삽입 정렬 — 목록은 작다).
void SortSignaturePins(Array<FunctionSignaturePin>& pins) noexcept {
    for (usize at = 1; at < pins.Size(); ++at) {
        for (usize back = at; back > 0 && pins[back].sortPriority < pins[back - 1].sortPriority;
             --back) {
            FunctionSignaturePin swapped = pins[back];
            pins[back] = pins[back - 1];
            pins[back - 1] = swapped;
        }
    }
}

// 입출력 노드 하나의 속성을 pin에 읽는다. 읽지 못하면 거짓이다. 오류: 할당 실패, 핀 키 intern.
Result<bool> ReadSignaturePin(NamePool& names, nodegraph::NodePropertyReader& properties,
                              bool input, FunctionSignaturePin& pin) noexcept {
    // 할당 실패만 오류로 넘긴다.
    const auto unreadable = [](ErrorCode error) noexcept {
        return error == ErrorCode::OutOfMemory ? Result<bool>::Failure(error)
                                               : Result<bool>::Success(false);
    };

    auto id = properties.ReadGuid("id", Guid{});
    if (!id) {
        return unreadable(id.Error());
    }

    auto priority = properties.ReadInteger("sortPriority", 0);
    if (!priority) {
        return unreadable(priority.Error());
    }

    auto name = properties.ReadText(input ? "inputName" : "outputName");
    if (!name) {
        return unreadable(name.Error());
    }

    pin.id = id.Value();
    pin.sortPriority = static_cast<int32>(priority.Value());
    pin.name = name.Value();
    if (input) {
        auto kind =
            properties.ReadInteger("inputType", static_cast<int64>(FunctionInputType::Vector3));
        if (!kind) {
            return unreadable(kind.Error());
        }

        auto relevance = properties.ReadInteger("blendInputRelevance",
                                                static_cast<int64>(BlendInputRelevance::General));
        if (!relevance) {
            return unreadable(relevance.Error());
        }

        // 핀의 표시만 정한다(번역의 핀 목록이 이 값에 걸리지 않게 읽지 못하면 거짓이다).
        auto preview = properties.ReadBool("usePreviewValueAsDefault", false);
        if (!preview && preview.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(preview.Error());
        }

        pin.type = static_cast<FunctionInputType>(kind.Value());
        pin.relevance = static_cast<BlendInputRelevance>(relevance.Value());
        pin.usePreviewValueAsDefault = preview && preview.Value();
        pin.attributes = pin.type == FunctionInputType::MaterialAttributes;
    }

    auto key = MaterialGuidPinKey(names, MaterialFunctionCallPinPrefix, pin.id);
    if (!key) {
        return Result<bool>::Failure(key.Error());
    }

    pin.key = key.Value();
    return Result<bool>::Success(true);
}

} // namespace

Result<void> ReadFunctionSignaturePins(NamePool& names, const MaterialNodeCatalog& catalog,
                                       const nodegraph::Graph& source,
                                       FunctionSignature& out) noexcept {
    out.inputs.Clear();
    out.outputs.Clear();
    out.hasStatic = false;
    const auto find = [&names](StringView text) noexcept {
        auto name = names.TryFind(text);
        return name ? name.Value() : Name();
    };
    const Name inputType = find(FunctionInputTypeName);
    const Name outputType = find(FunctionOutputTypeName);
    const Name layerOutputType = find(LayerOutputTypeName);
    SystemAllocator scratch;
    for (usize at = 0; at < source.nodes.Size(); ++at) {
        const nodegraph::GraphNode& node = source.nodes[at];
        const bool input = inputType.IsValid() && node.type == inputType;
        const bool layerOutput = layerOutputType.IsValid() && node.type == layerOutputType;
        const bool output = layerOutput || (outputType.IsValid() && node.type == outputType);
        if (!input && !output) {
            continue;
        }

        const MaterialNodeDefinition* definition = catalog.Find(node.type);
        if (definition == nullptr || definition->propertiesSchema == nullptr) {
            continue;
        }

        auto reader = nodegraph::NodePropertyReader::Open(scratch, node.properties.bytes.View(),
                                                          definition->propertiesSchema());
        if (!reader) {
            if (reader.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(reader.Error());
            }

            continue;
        }

        FunctionSignaturePin pin;
        pin.node = at;
        pin.attributes = layerOutput;
        auto read = ReadSignaturePin(names, reader.Value(), input, pin);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        if (!read.Value()) {
            continue;
        }

        if (auto added = input ? out.inputs.TryPushBack(pin) : out.outputs.TryPushBack(pin);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void SortFunctionSignature(FunctionSignature& signature) noexcept {
    SortSignaturePins(signature.inputs);
    SortSignaturePins(signature.outputs);
}

} // namespace rocks::material::detail
