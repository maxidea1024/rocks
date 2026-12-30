#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialParameterList.h"

#include <Core/Move.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks::editor {

namespace {

// 앞의 일곱은 한 칸으로 보일 수 있는 값이다. Curve Atlas Row는 행의 값보다 커브가 앞이다(UE와
// 같다).
constexpr StringView ParameterValueFields[] = {"curve",
                                               "defaultValue",
                                               "texture",
                                               "textureCollection",
                                               "sparseVolumeTexture",
                                               "virtualTexture",
                                               "font",
                                               "fontTexturePage",
                                               "atlas",
                                               "defaultR",
                                               "defaultG",
                                               "defaultB",
                                               "defaultA"};
constexpr usize ParameterRowFieldCount = 7;

} // namespace

Span<const StringView> MaterialParameterValueFields() noexcept {
    return ParameterValueFields;
}

bool HasMaterialNodeField(const TypeSchema& schema, StringView field) noexcept {
    for (const FieldSchema& entry : schema.fields) {
        if (StringView(entry.name.Data(), entry.name.Size()) == field) {
            return true;
        }
    }

    return false;
}

StringView
MaterialParameterValueField(const material::MaterialNodeDefinition& definition) noexcept {
    const TypeSchema& schema = definition.propertiesSchema();
    for (const StringView field : MaterialParameterValueFields().Left(ParameterRowFieldCount)) {
        if (HasMaterialNodeField(schema, field)) {
            return field;
        }
    }

    return {};
}

Result<void> CollectMaterialParameters(Allocator& allocator, const nodegraph::GraphReadView& view,
                                       const material::MaterialNodeCatalog& catalog,
                                       Array<MaterialParameterEntry>& out) noexcept {
    out.Clear();
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const material::MaterialNodeDefinition* definition = catalog.Find(node.type);
            if (definition == nullptr || definition->parameterValue == nullptr ||
                definition->propertiesSchema == nullptr) {
                continue;
            }

            auto reader = nodegraph::NodePropertyReader::Open(
                allocator, node.properties.bytes.View(), definition->propertiesSchema());
            material::MaterialParameterMetadata metadata;
            Result<bool> read = reader ? definition->parameterValue(reader.Value(), metadata)
                                       : Result<bool>::Failure(reader.Error());
            if (!read) {
                if (read.Error() == ErrorCode::OutOfMemory) {
                    return Result<void>::Failure(read.Error());
                }

                continue;
            }

            if (!read.Value()) {
                continue;
            }

            MaterialParameterEntry entry(allocator);
            entry.place = {.graph = graph.id, .node = node.id};
            entry.definition = definition;
            entry.type = metadata.type;
            entry.parameterId = metadata.parameterId;
            entry.sortPriority = metadata.sortPriority;
            entry.primitiveDataIndex = metadata.primitiveDataIndex;
            entry.usesAtlasRow = metadata.usedAsAtlasPosition;
            for (usize channel = 0; channel < material::MaterialParameterComponents; ++channel) {
                entry.defaults[channel] = metadata.defaults[channel];
            }

            Result<void> added = entry.name.TryAssign(metadata.name);
            if (added) {
                added = entry.group.TryAssign(metadata.group);
            }

            if (added) {
                added = out.TryPushBack(Move(entry));
            }

            if (!added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

bool SameMaterialParameterName(StringView left, StringView right) noexcept {
    return !left.IsEmpty() && nodegraph::CompareNameText(left, right) == 0;
}

Result<void> AppendEscapedMaterialName(StringBuilderBase& out, StringView name) noexcept {
    Result<void> built = Result<void>::Success();
    // 바꿀 글자 사이를 통째로 붙인다(한글 같은 여러 바이트 글자를 가르지 않는다).
    usize start = 0;
    for (usize index = 0; built && index <= name.ByteCount(); ++index) {
        const StringView letter =
            index < name.ByteCount() ? name.SliceBytes(index, 1) : StringView();
        const StringView replaced = letter == "%"   ? StringView("%25")
                                    : letter == "|" ? StringView("%7C")
                                    : letter == "/" ? StringView("%2F")
                                                    : StringView();
        if (replaced.IsEmpty() && index < name.ByteCount()) {
            continue;
        }

        built = out.TryAppend(name.SliceBytes(start, index - start));
        if (built) {
            built = out.TryAppend(replaced);
        }

        start = index + 1;
    }

    return built;
}

Result<void> AppendMaterialParameterCategory(StringBuilderBase& out, AssetId asset,
                                             StringView group) noexcept {
    if (auto built = out.TryAppendFormat("{}:", asset); !built) {
        return built;
    }

    return AppendEscapedMaterialName(out, group);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
