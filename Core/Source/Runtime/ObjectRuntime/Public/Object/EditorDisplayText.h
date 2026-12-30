#pragma once

#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Meta/EditorMetadata.h>
#include <Meta/TypeSchema.h>

// 편집 메타데이터 표시 문구 조회다(Docs/Design/EditorMetadata 1.3·1.4절, Docs/Design/Localization
// 6.2절). Inspector·선택 목록·배치 목록·프로젝트 설정이 필드·타입·enum 표시 문구를 이 함수들로만
// 읽는다(블록을 직접 해석하지 않게).
//
// 두 갈래다:
// - `…Source` 함수는 영어 원문이다. 번역 수집(text-sync)과 원문 검색이 쓴다.
// - DefaultDisplayName(원문 String — 도구 이름에서 만든 기본 표시 이름)을 빼면, 이름에 Source가
//   없는 함수는 번역 대상 Text(Text::Metadata — 서식이 아닌 문구)다. 화면에 보일
//   글은 이것으로 만들어 그 창의 문맥으로 푼다(언어를 바꾸면 다시 푼다). id는
//   Localization/MetadataTextId.h 규칙이다.
namespace rocks {

// DisplayName이 없을 때의 기본 표시 이름을 out(덮어쓴다)에 쓴다(EditorMetadata 1.4절). UE 5.8
// FName::NameToDisplayString(Runtime/Core/Private/UObject/UnrealNames.cpp:2724-2890)을 옮긴
// 것이다: 대문자·숫자 연속은 한 낱말로 묶고, 소문자 뒤 대문자·숫자 앞에서 낱말을 나누며, '_'는
// 공백, 첫 글자와 낱말 첫 글자는 대문자, 관사·전치사(In·As·To·Or·At·On·If·Be·By·The·For·And·With·
// When·From — 뒤 글자가 소문자가 아니고 끝이 아닐 때)는 소문자로 바꾼다. 다른 점: bool 첫 'b'
// 떼기(Rocks bool 이름은 b 접두를 쓰지 않는다)와 실행 중 등록하는 예외 낱말 목록이 없다. 입력은
// 도구 이름(ASCII)이고 ASCII 밖 byte는 그대로 옮긴다.
//
// 사용 예:
//   String name(allocator);
//   DefaultDisplayName("relativeTransform", name); // "Relative Transform"
//   DefaultDisplayName("use3DSound", name);        // "Use 3DSound"
//
// 오류: 할당 실패(OutOfMemory — out은 비어 있다).
ROCKS_OBJECTRUNTIME_API Result<void> DefaultDisplayName(StringView toolName, String& out) noexcept;

// 필드 표시 이름 원문을 out(덮어쓴다)에 쓴다: displayName이 있으면 그것, 없으면 실효 도구 이름의
// DefaultDisplayName이다. 오류: 할당 실패.
ROCKS_OBJECTRUNTIME_API Result<void> FieldDisplayNameSource(const FieldSchema& field,
                                                            String& out) noexcept;

// 타입 표시 이름 원문을 out(덮어쓴다)에 쓴다: 편집 블록 DisplayName이 있으면 그것, 없으면 도구
// 이름(없으면 이름)의 DefaultDisplayName이다(EditorMetadata 1.4절). 오류: 할당 실패.
ROCKS_OBJECTRUNTIME_API Result<void> TypeDisplayNameSource(const TypeSchema& schema,
                                                           String& out) noexcept;

// enum 표시 이름 원문을 out(덮어쓴다)에 쓴다: 편집 블록 DisplayName이 있으면 그것, 없으면 enum
// 이름의 끝 조각("rocks::AdditiveType" → "AdditiveType")의 DefaultDisplayName이다. 오류: 할당
// 실패.
ROCKS_OBJECTRUNTIME_API Result<void> EnumDisplayNameSource(const EnumSchema& schema,
                                                           String& out) noexcept;

// 열거자 표시 이름 원문을 out(덮어쓴다)에 쓴다: displayName이 있으면 그것, 없으면 실효 도구
// 이름의 DefaultDisplayName이다. 오류: index가 범위 밖이면 InvalidArgument, 할당 실패.
ROCKS_OBJECTRUNTIME_API Result<void> EnumeratorDisplayNameSource(const EnumSchema& schema,
                                                                 usize index, String& out) noexcept;

// 세부 패널 버튼 글 원문을 out(덮어쓴다)에 쓴다: displayName이 있으면 그것, 없으면 함수 이름의
// DefaultDisplayName이다(Docs/Design/ScriptRuntime/55-EI13.ko.md 55.4절). 도움말 원문은 button.help
// 그대로다. 오류: 할당 실패.
ROCKS_OBJECTRUNTIME_API Result<void> EditorButtonDisplayNameSource(const EditorButtonMeta& button,
                                                                   String& out) noexcept;

// 도움말 원문(편집 블록 Help — 없으면 빈 값)이다. 할당하지 않는다. schema·field가 사는 동안
// 유효하다. 열거자 색인이 범위 밖이면 빈 값이다.
ROCKS_OBJECTRUNTIME_API StringView TypeHelpSource(const TypeSchema& schema) noexcept;
ROCKS_OBJECTRUNTIME_API StringView FieldHelpSource(const FieldSchema& field) noexcept;
ROCKS_OBJECTRUNTIME_API StringView EnumHelpSource(const EnumSchema& schema) noexcept;
ROCKS_OBJECTRUNTIME_API StringView EnumeratorHelpSource(const EnumSchema& schema,
                                                        usize index) noexcept;

// 필드 범주 경로 원문(편집 블록 Category — "A|B", 없으면 빈 값)이다. 할당하지 않는다. field가
// 사는 동안 유효하다.
ROCKS_OBJECTRUNTIME_API StringView FieldCategorySource(const FieldSchema& field) noexcept;

// 필드 표시 이름 Text다(원문은 FieldDisplayNameSource, 종류 FieldDisplayName). declaring은 필드를
// 선언한 타입이다: 상속 필드도 그 필드를 가진 가장 먼 조상이다(파생마다 id가 달라지지 않게 —
// EditorMetadata 1.3절). 찾는 일은 호출자가 한다(Inspector는 조상 lease를 이미 쥔다).
// 오류: declaring의 필드 표에 field.id가 없으면 InvalidArgument, 그리고 Text::Metadata·할당 오류.
//
// 사용 예:
//   auto name = FieldDisplayName(declaring.Schema(), field);
//   if (name) { label.SetText(Move(name.Value())); }
ROCKS_OBJECTRUNTIME_API Result<Text> FieldDisplayName(const TypeSchema& declaring,
                                                      const FieldSchema& field) noexcept;

// 필드 도움말 Text다(종류 FieldHelp). 도움말이 없으면 빈 Text(성공)다. 오류는 FieldDisplayName과
// 같다.
ROCKS_OBJECTRUNTIME_API Result<Text> FieldHelp(const TypeSchema& declaring,
                                               const FieldSchema& field) noexcept;

// 타입 표시 이름·도움말 Text다(종류 TypeDisplayName·TypeHelp, item은 빈 Guid). 도움말이 없으면
// 빈 Text다. 오류: Text::Metadata·할당 오류.
//
// 사용 예:
//   auto title = TypeDisplayName(GeneratedType<PhysicsSettings>::Schema()); // "Physics"
ROCKS_OBJECTRUNTIME_API Result<Text> TypeDisplayName(const TypeSchema& schema) noexcept;
ROCKS_OBJECTRUNTIME_API Result<Text> TypeHelp(const TypeSchema& schema) noexcept;

// 세부 패널 버튼의 글·도움말 Text다(종류 FunctionDisplayName·FunctionHelp, item은 함수 ID).
// declaring은 버튼을 선언한 타입이다(CollectEditorButtons가 준 EditorButton::owner의 schema).
// 도움말이 없으면 빈 Text다. 오류: declaring의 버튼 목록에 button.function이 없으면
// InvalidArgument, 그리고 Text::Metadata·할당 오류.
//
// 사용 예:
//   auto label = EditorButtonDisplayName(button.owner.Schema(), *button.meta); // "Rebuild Preview"
ROCKS_OBJECTRUNTIME_API Result<Text>
EditorButtonDisplayName(const TypeSchema& declaring, const EditorButtonMeta& button) noexcept;
ROCKS_OBJECTRUNTIME_API Result<Text> EditorButtonHelp(const TypeSchema& declaring,
                                                      const EditorButtonMeta& button) noexcept;

// enum 표시 이름·도움말 Text다(종류 EnumDisplayName·EnumHelp, owner는 enum의 TypeId). 도움말이
// 없으면 빈 Text다. 오류: Text::Metadata·할당 오류.
ROCKS_OBJECTRUNTIME_API Result<Text> EnumDisplayName(const EnumSchema& schema) noexcept;
ROCKS_OBJECTRUNTIME_API Result<Text> EnumHelp(const EnumSchema& schema) noexcept;

// 열거자 표시 이름·도움말 Text다(종류 EnumeratorDisplayName·EnumeratorHelp, item은
// MetadataEnumeratorItem(값)). index는 schema.values의 색인이다. 도움말이 없으면 빈 Text다.
// 오류: index가 범위 밖이면 InvalidArgument, Text::Metadata·할당 오류.
//
// 사용 예:
//   auto label = EnumeratorDisplayName(GeneratedType<AdditiveType>::Schema(), 1); // "Local Space"
ROCKS_OBJECTRUNTIME_API Result<Text> EnumeratorDisplayName(const EnumSchema& schema,
                                                           usize index) noexcept;
ROCKS_OBJECTRUNTIME_API Result<Text> EnumeratorHelp(const EnumSchema& schema, usize index) noexcept;

// 범주 경로 하나의 Text다(Docs/Design/Localization 6.2절 — 분류 이름마다 하나, 모든 타입이
// 공유). path는 '|'로 이은 경로의 앞부분 전체("Rendering|Lighting")이고, 원문은 끝
// 조각("Lighting"), id는 CategoryTextId(path)다. 범주 행 하나마다 그 행까지의 경로로 부른다.
// 오류: path가 비었거나 빈 조각("A||B", 앞뒤 '|')이 있거나 잘못된 UTF-8이면 InvalidArgument,
// Text::Metadata·할당 오류.
//
// 사용 예:
//   auto heading = CategoryText("Rendering|Lighting"); // 원문 "Lighting"
ROCKS_OBJECTRUNTIME_API Result<Text> CategoryText(StringView path) noexcept;

} // namespace rocks
