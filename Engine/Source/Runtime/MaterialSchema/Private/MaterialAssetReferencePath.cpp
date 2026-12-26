#include <MaterialSchema/MaterialAssetReference.generated.h>
#include <MaterialSchema/MaterialAssetReferencePath.h>
#include <Meta/TypeSchema.h>

// 에셋 참조 선언의 해석이다(Docs/Design/MaterialSystem 19.4.3절, Docs/Design/Terrain 14.6.1절).
namespace rocks::material {

namespace {

// 배열 필드 이름과 원소 필드 이름 사이다.
constexpr StringView ElementSeparator = "[].";

const FieldSchema* FindReferenceField(const TypeSchema& schema, StringView name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return &field;
        }
    }

    return nullptr;
}

bool IsReferenceType(const ValueType& value) noexcept {
    return value.kind == ValueKind::Struct &&
           value.type == GeneratedType<MaterialAssetReference>::Schema().id;
}

} // namespace

Optional<MaterialAssetReferencePath>
ResolveMaterialAssetReference(const TypeSchema& properties,
                              const MaterialAssetReferenceField& declared) noexcept {
    using Found = Optional<MaterialAssetReferencePath>;
    const usize at = declared.field.Find(ElementSeparator);
    if (at == StringView::NotFound) {
        const FieldSchema* field = FindReferenceField(properties, declared.field);
        const bool valid =
            declared.elementSchema == nullptr && field != nullptr && IsReferenceType(field->value);
        return valid ? Found(MaterialAssetReferencePath{StringView(), declared.field}) : Found();
    }

    if (declared.elementSchema == nullptr) {
        return Found();
    }

    const usize rest = at + ElementSeparator.ByteCount();
    const StringView list(declared.field.Data(), at);
    const StringView name(declared.field.Data() + rest, declared.field.ByteCount() - rest);
    const TypeSchema& element = declared.elementSchema();
    const FieldSchema* array = FindReferenceField(properties, list);
    const FieldSchema* field = FindReferenceField(element, name);
    const bool valid = array != nullptr && array->value.kind == ValueKind::Array &&
                       array->element.kind == ValueKind::Struct &&
                       array->element.type == element.id && field != nullptr &&
                       IsReferenceType(field->value);
    return valid ? Found(MaterialAssetReferencePath{list, name}) : Found();
}

} // namespace rocks::material
