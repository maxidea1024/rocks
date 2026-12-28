#pragma once

#include <Core/Result.h>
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
    EnumeratorHelp = 8,
    FunctionDisplayName = 9,
    FunctionHelp = 10
};

// 메타데이터 문구의 TextId다: DeriveGuid(MetadataTextIdDomain, [GuidBytes(owner), GuidBytes(item),
// [kind]]). owner는 선언한 타입의 TypeId(상속 필드도 기반 타입, enum이면 enum의 TypeId), item은
// 필드면 FieldId, 함수(세부 패널 버튼)면 함수 ID, 타입·enum 자체면 빈 Guid, 열거자면
// MetadataEnumeratorItem(값)이다. 안정 ID로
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

// 메타데이터 번역 파일 키의 글자 수다(Core Guid "{}" 표준형 — 소문자 16진수 32자와 하이픈 넷).
inline constexpr usize MetadataTextKeyChars = 36;

// 메타데이터 번역 파일(`<언어>/Meta/<모듈>.json5`)의 항목 키를 TextId로 읽는다(Docs/Design/
// Localization 7.3절 "LZ5a2a 구현 규칙"). 키는 Core Guid "{}" 표준형만 받는다 — 소문자 16진수,
// 8-4-4-4-12 자리의 하이픈. 파일 키의 표기가 하나라야 diff·찾기가 흔들리지 않으므로 대문자·
// 하이픈 없는 32자·중괄호 표기는 받지 않는다. text-sync가 쓰고 catalog 읽기·검사 도구가 읽는다.
// 할당하지 않는다.
//
// 사용 예:
//   auto id = TryParseMetadataTextKey("3f2a9c1e-7b4d-4e8f-9a01-2c3d4e5f6a7b");
//   if (!id) { /* 표준형이 아니다 — 그 항목을 거부한다 */ }
//
// 오류: 표준형이 아니거나 0 id(빈 Guid — 메타데이터 문구가 아니다)면 InvalidArgument.
ROCKS_LOCALIZATION_API Result<TextId> TryParseMetadataTextKey(StringView key) noexcept;

} // namespace rocks
