#pragma once

#include <Core/Text/StringView.h>
#include <MaterialSchema/MaterialAssetReferenceRole.h>
#include <Meta/TypeSchema.h>

namespace rocks::material {

// 노드 정의가 선언하는 에셋 참조 하나다(Docs/Design/MaterialSystem 19.4.3절 "참조 선언", 배열
// 원소는 Docs/Design/Terrain 14.6.1절). field는 둘 중 하나다(등록 검사):
// - "texture": 속성 struct의 최상위 MaterialAssetReference 필드.
// - "types[].grass": struct 배열 필드 types의 원소마다의 MaterialAssetReference 필드 grass.
//   elementSchema에 원소 struct의 schema를 준다.
// assetType은 받는 에셋의 형식이다. 역할이 Opaque일 때만, 그리고 반드시 준다(등록 검사). 다른
// 역할은 형식이 정해져 있다.
// pageField는 글꼴의 페이지 번호를 담은 int32 속성의 이름이다. 역할이 Font일 때만, 그리고 반드시
// 준다(등록 검사). Font 참조는 최상위 필드만 받는다(6.15절).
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
    TypeId (*assetType)() noexcept = nullptr;
    StringView pageField = {};
};

} // namespace rocks::material
