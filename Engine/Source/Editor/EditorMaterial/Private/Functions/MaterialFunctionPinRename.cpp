#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialFunctionPinRename.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/GraphEditing/GraphNodePropertyEdit.h>
#include <MaterialSchema/MaterialFunctionPinName.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <Meta/TypeSchema.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>

namespace rocks::editor {

namespace {

// properties의 이름 필드만 name으로 바꾼다.
Result<void> WriteName(Allocator& allocator, const TypeSchema& schema, StringView field,
                       StringView name, Array<uint8>& properties) noexcept {
    auto reader = nodegraph::NodePropertyReader::Open(allocator, properties.View(), schema);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    nodegraph::NodePropertyWriter writer(allocator, schema);
    if (auto written = writer.WriteText(field, name); !written) {
        return written;
    }

    const StringView replaced[] = {field};
    if (auto copied = writer.CopyFieldsExcept(reader.Value(), replaced); !copied) {
        return copied;
    }

    auto record = writer.Finish();
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    properties = Move(record.Value());
    return Result<void>::Success();
}

} // namespace

Result<void> KeepFunctionPinNamesUnique(Allocator& allocator,
                                        const material::MaterialNodeCatalog& catalog,
                                        GraphNodePropertyChange& change) noexcept {
    // 함께 고치는 다음 노드는 앞에서 준 이름도 피한다. 입력과 출력의 이름은 서로 견주지 않는다.
    struct Given {
        StringView field;
        Array<String> names;
    };

    Array<Given> given(allocator);
    for (GraphNodePropertyEdit& edit : change.nodes) {
        const nodegraph::Graph* graph = change.view.FindGraph(edit.place.graph);
        const nodegraph::GraphNode* node =
            graph != nullptr ? change.view.FindNode(*graph, edit.place.node) : nullptr;
        const material::MaterialNodeDefinition* definition =
            node != nullptr ? catalog.Find(node->type) : nullptr;
        const StringView field = definition != nullptr
                                     ? material::MaterialFunctionPinNameField(definition->type)
                                     : StringView();
        if (field.IsEmpty()) {
            continue;
        }

        const TypeSchema& schema = definition->propertiesSchema();
        auto edited =
            nodegraph::NodePropertyReader::Open(allocator, edit.properties.View(), schema);
        auto name =
            edited ? edited.Value().ReadText(field) : Result<StringView>::Failure(edited.Error());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        // 이름을 바꾸지 않은 편집은 그대로 둔다(옛 문서의 겹친 이름도 고치지 않는다). 옛 속성을
        // 읽지 못하면 바꾼 것으로 본다.
        auto stored =
            nodegraph::NodePropertyReader::Open(allocator, node->properties.bytes.View(), schema);
        const auto before =
            stored ? stored.Value().ReadText(field) : Result<StringView>::Failure(stored.Error());
        if (before && before.Value() == name.Value()) {
            continue;
        }

        Given* group = nullptr;
        for (Given& entry : given) {
            group = entry.field == field ? &entry : group;
        }

        if (group == nullptr) {
            if (auto added =
                    given.TryPushBack(Given{.field = field, .names = Array<String>(allocator)});
                !added) {
                return added;
            }

            group = &given[given.Size() - 1];
        }

        StringBuilder<> unique(allocator);
        String kept(allocator);
        Result<void> done = material::MakeMaterialFunctionPinName(
            change.view, catalog, definition->type, name.Value(), edit.place.node,
            group->names.View(), allocator, unique);
        if (done && unique.View() != name.Value()) {
            done = WriteName(allocator, schema, field, unique.View(), edit.properties);
        }

        if (done) {
            done = kept.TryAssign(unique.View());
        }

        if (done) {
            done = group->names.TryPushBack(Move(kept));
        }

        if (!done) {
            return done;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
