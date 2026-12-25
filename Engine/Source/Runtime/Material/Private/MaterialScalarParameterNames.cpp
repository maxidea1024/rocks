#include <Material/MaterialScalarParameterNames.h>

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/NameText.h>
#include <MaterialSchema/Nodes/Parameters/CurveAtlasRowParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/ScalarParameterProperties.generated.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks {

namespace material_scalar_parameter_names_file {

namespace {

// 노드의 parameterName이다. 읽지 못하면 None이다. 오류: 이름과 할당의 오류.
Result<Name> ReadParameterName(NamePool& names, const nodegraph::GraphNode& node,
                               const TypeSchema& schema) noexcept {
    SystemAllocator scratch;
    auto reader =
        nodegraph::NodePropertyReader::Open(scratch, node.properties.bytes.View(), schema);
    const auto text = reader ? reader.Value().ReadText("parameterName")
                             : Result<StringView>::Failure(reader.Error());
    if (!text) {
        return text.Error() == ErrorCode::OutOfMemory ? Result<Name>::Failure(text.Error())
                                                      : Result<Name>::Success(Name());
    }

    return names.TryIntern(text.Value());
}

bool ContainsText(const Array<Name>& names, usize first, Name name) noexcept {
    for (usize index = first; index < names.Size(); ++index) {
        if (IsSameNameText(names[index], name)) {
            return true;
        }
    }

    return false;
}

} // namespace

} // namespace material_scalar_parameter_names_file

using namespace material_scalar_parameter_names_file;

Result<void> CollectMaterialScalarParameterNames(NamePool& names,
                                                 const nodegraph::GraphDocument& document,
                                                 Array<Name>& out) noexcept {
    // 풀에 없는 종류는 문서에도 없다.
    const auto scalar = names.TryFind("Material.ScalarParameter");
    const auto row = names.TryFind("Material.CurveAtlasRowParameter");
    const usize first = out.Size();
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const TypeSchema* schema = nullptr;
            if (scalar && node.type == scalar.Value()) {
                schema = &GeneratedType<material::ScalarParameterProperties>::Schema();
            } else if (row && node.type == row.Value()) {
                schema = &GeneratedType<material::CurveAtlasRowParameterProperties>::Schema();
            } else {
                continue;
            }

            const auto name = ReadParameterName(names, node, *schema);
            if (!name) {
                return Result<void>::Failure(name.Error());
            }

            if (name.Value().IsNone() || ContainsText(out, first, name.Value())) {
                continue;
            }

            if (auto added = out.TryPushBack(name.Value()); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
