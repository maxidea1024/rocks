#include <Material/MaterialScalarParameterNames.h>

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/MaterialSchemaModule.h>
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

bool ContainsFrom(const Array<Name>& names, usize first, Name name) noexcept {
    for (usize index = first; index < names.Size(); ++index) {
        if (names[index] == name) {
            return true;
        }
    }

    return false;
}

// 파라미터 노드의 종류 하나다.
struct ParameterType {
    Name type{};
    const TypeSchema* schema = nullptr;
};

// 엔진의 파라미터 노드 가운데 스칼라이거나(scalars) 그 나머지를 모은다. 오류: 할당 실패.
Result<void> CollectTypes(const NamePool& names, bool scalars, Array<ParameterType>& out) noexcept {
    for (const Span<const material::MaterialNodeDefinition> group :
         material::BuiltinMaterialNodeGroups()) {
        for (const material::MaterialNodeDefinition& definition : group) {
            const bool scalar = definition.type == StringView("Material.ScalarParameter") ||
                                definition.type == StringView("Material.CurveAtlasRowParameter");
            if (scalar != scalars || definition.propertiesSchema == nullptr ||
                !material::HasNodeFlag(definition.flags, material::MaterialNodeFlags::Parameter)) {
                continue;
            }

            // 풀에 없는 종류는 문서에도 없다.
            const auto type = names.TryFind(definition.type);
            if (!type) {
                continue;
            }

            if (auto added = out.TryPushBack(
                    {.type = type.Value(), .schema = &definition.propertiesSchema()});
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> CollectNames(NamePool& names, const nodegraph::GraphDocument& document, bool scalars,
                          Array<Name>& out) noexcept {
    SystemAllocator scratch;
    Array<ParameterType> types(scratch);
    if (auto collected = CollectTypes(names, scalars, types); !collected) {
        return collected;
    }

    const usize first = out.Size();
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const TypeSchema* schema = nullptr;
            for (const ParameterType& type : types) {
                schema = type.type == node.type ? type.schema : schema;
            }

            if (schema == nullptr) {
                continue;
            }

            const auto name = ReadParameterName(names, node, *schema);
            if (!name) {
                return Result<void>::Failure(name.Error());
            }

            if (name.Value().IsNone() || ContainsFrom(out, first, name.Value())) {
                continue;
            }

            if (auto added = out.TryPushBack(name.Value()); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

} // namespace material_scalar_parameter_names_file

using namespace material_scalar_parameter_names_file;

Result<void> CollectMaterialScalarParameterNames(NamePool& names,
                                                 const nodegraph::GraphDocument& document,
                                                 Array<Name>& out) noexcept {
    return CollectNames(names, document, true, out);
}

Result<void> CollectMaterialOtherParameterNames(NamePool& names,
                                                const nodegraph::GraphDocument& document,
                                                Array<Name>& out) noexcept {
    return CollectNames(names, document, false, out);
}

} // namespace rocks
