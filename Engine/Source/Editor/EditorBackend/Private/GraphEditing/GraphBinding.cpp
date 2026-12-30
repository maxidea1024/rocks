#include <EditorBackend/GraphEditing/GraphBinding.h>

namespace rocks::editor::detail {

Guid FindDeclaredFieldId(const TypeSchema& schema, StringView name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    return Guid{};
}

} // namespace rocks::editor::detail
