#pragma once

#include <Core/Text/StringView.h>
#include <MaterialSchema/MaterialAssetReferenceRole.h>

namespace rocks {

struct TypeSchema;

} // namespace rocks

namespace rocks::material {

// 노드 정의가 선언하는 에셋 참조 하나다(Docs/Design/MaterialSystem 19.4.3절 "참조 선언", 배열
// 원소는 Docs/Design/Terrain 14.6.1절). field는 둘 중 하나다(등록 검사):
// - "texture": 속성 struct의 최상위 MaterialAssetReference 필드.
// - "types[].grass": struct 배열 필드 types의 원소마다의 MaterialAssetReference 필드 grass.
//   elementSchema에 원소 struct의 schema를 준다.
//
// 사용 예:
//   constexpr MaterialAssetReferenceField SampleReferences[] = {
//       {"texture", MaterialAssetReferenceRole::Texture},
//       {"types[].mask", MaterialAssetReferenceRole::Texture, &GeneratedType<GrassEntry>::Schema}};
//   MaterialNode("Material.TextureSample").AssetReferences(SampleReferences)
struct MaterialAssetReferenceField {
    StringView field;
    MaterialAssetReferenceRole role = MaterialAssetReferenceRole::Texture;
    const TypeSchema& (*elementSchema)() noexcept = nullptr;
};

} // namespace rocks::material
