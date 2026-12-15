#pragma once

#include <Localization/Catalog.h>

namespace rocks {

// 리플렉션 메타데이터 문구(DisplayName·Help·Category)의 정체성이다(Docs/Design/Localization 6.2절
// "LZ5a1 구현 규칙"). 표시하는 쪽(ObjectRuntime Object/EditorDisplayText.h)과 수집하는
// 쪽(text-sync)이 같은 byte 배치를 쓰도록 여기 한 곳에 둔다. 입력 형식을 바꾸면 도메인 판을 올린다.
inline constexpr StringView MetadataTextIdDomain = "Rocks.Text.Meta.v1";
inline constexpr StringView CategoryTextIdDomain = "Rocks.Text.Category.v1";

// 메타데이터 문구의 종류다. 값은 id 입력 byte이므로 바꾸지 않는다(더하기만 한다).
enum class MetadataTextKind : uint8 {
    TypeDisplayName = 1,
    TypeHelp = 2,
    FieldDisplayName = 3,
    FieldHelp = 4,
    EnumDisplayName = 5,
    EnumHelp = 6,
    EnumeratorDisplayName = 7,
    EnumeratorHelp = 8
};

// 메타데이터 문구의 TextId다: DeriveGuid(MetadataTextIdDomain, [GuidBytes(owner), GuidBytes(item),
// [kind]]). owner는 선언한 타입의 TypeId(상속 필드도 기반 타입, enum이면 enum의 TypeId), item은
// 필드면 FieldId, 타입·enum 자체면 빈 Guid, 열거자면 MetadataEnumeratorItem(값)이다. 안정 ID로
// 만들므로 필드·타입 이름을 바꿔도 번역이 남는다.
//
// 사용 예:
//   const TextId id = MetadataTextId(schema.id, field.id, MetadataTextKind::FieldHelp);
ROCKS_LOCALIZATION_API TextId MetadataTextId(Guid owner, Guid item, MetadataTextKind kind) noexcept;

// 열거자의 item이다: Guid{high = 0, low = value의 2의 보수 uint64}.
constexpr Guid MetadataEnumeratorItem(int64 value) noexcept {
    return Guid{0, static_cast<uint64>(value)};
}

// 범주 경로의 TextId다: DeriveGuid(CategoryTextIdDomain, [path byte]). path는 '|'로 이은 범주
// 경로의 앞부분 전체다("Rendering", "Rendering|Lighting" — 각각이 항목). 같은 경로는 모든
// 타입에서 한 번만 번역한다. 검사하지 않는다(경로 규칙은 CategoryText가 본다).
//
// 사용 예:
//   const TextId id = CategoryTextId("Rendering|Lighting");
ROCKS_LOCALIZATION_API TextId CategoryTextId(StringView path) noexcept;

} // namespace rocks
