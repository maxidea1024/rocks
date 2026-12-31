#pragma once

#include <Core/Text/StringView.h>

namespace rocks {
struct TypeSchema;
} // namespace rocks

namespace rocks::material {

// 핀 키를 만드는 원소의 Guid 필드 이름이다.
inline constexpr StringView MaterialPinElementIdField = "id";

// 원소마다 입력 핀을 만드는 struct 배열 속성의 선언이다(Docs/Design/MaterialEditor 7.7절). 핀 키는
// 원소의 id로 만든다. 편집기는 이 선언을 보고 원소를 더하거나 복제할 때 새 id와 겹치지 않는 이름을
// 주고, 핀 이름 자리에 에셋의 이름을 보인다. 번역은 이 선언을 쓰지 않는다. 등록 검사:
// - field는 속성 struct의 최상위 배열이고 원소가 elementSchema다. 원소에는 Guid 필드 "id"가 있다.
// - nameField와 emptyName은 함께 준다. nameField는 원소의 String·Name 필드다.
// - assetField와 pinPrefix는 함께 준다. assetField는 원소의 MaterialAssetReference 필드다.
//
// 사용 예:
//   constexpr MaterialPinElementField GrassElements[] = {
//       {.field = "grassTypes",
//        .elementSchema = &GeneratedType<TerrainGrassInput>::Schema,
//        .nameField = "name",
//        .emptyName = "Input"}};
//   MaterialNode("Terrain.GrassOutput").PinElements(GrassElements)
struct MaterialPinElementField {
    StringView field;
    const TypeSchema& (*elementSchema)() noexcept = nullptr;
    // 노드 안에서 겹치지 않게 할 이름 필드와, 이름이 비었을 때 줄 이름이다.
    StringView nameField{};
    StringView emptyName{};
    // 핀의 이름으로 보일 에셋의 참조 필드와 그 핀 키의 접두다(MaterialGuidPinKey).
    StringView assetField{};
    StringView pinPrefix{};
};

} // namespace rocks::material
