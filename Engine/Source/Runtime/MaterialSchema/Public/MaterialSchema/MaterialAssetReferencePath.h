#pragma once

#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <MaterialSchema/MaterialAssetReferenceField.h>

namespace rocks {

struct TypeSchema;

} // namespace rocks

namespace rocks::material {

// 참조 선언(MaterialAssetReferenceField::field)을 나눈 것이다. 등록 검사와 참조 수집이 함께 쓴다.
struct MaterialAssetReferencePath {
    // struct 배열 필드 이름이다. 비어 있으면 field가 속성 struct의 최상위 필드다.
    StringView list;
    // MaterialAssetReference 필드 이름이다.
    StringView field;
};

// declared를 속성 schema에서 찾아 나눈다. schema에 없거나 형이 맞지 않으면(최상위 필드가
// MaterialAssetReference가 아님, 배열 원소가 elementSchema의 struct가 아님) 빈 값이다.
//
// 사용 예:
//   if (auto path = ResolveMaterialAssetReference(definition.propertiesSchema(), declared)) {
//       // path->list가 비었으면 OpenStruct(path->field), 아니면 원소마다 OpenStruct
//   }
ROCKS_MATERIALSCHEMA_API Optional<MaterialAssetReferencePath>
ResolveMaterialAssetReference(const TypeSchema& properties,
                              const MaterialAssetReferenceField& declared) noexcept;

} // namespace rocks::material
