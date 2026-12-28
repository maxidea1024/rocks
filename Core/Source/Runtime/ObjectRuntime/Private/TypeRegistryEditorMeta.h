#pragma once

#include <Meta/TypeSchema.h>

// 등록이 편집 메타데이터 블록(Docs/Design/EditorMetadata 1.1절)을 검사·배치·깊게 복사하는 내부
// 도우미다(정의는 TypeRegistryEditorMeta.cpp). 클래스·struct 등록은 필드 블록과 타입 블록을, enum
// 등록은 enum 블록을 쓴다. 검사는 형식(알 수 없는 비트·종류)과 의미(숫자 한정자 종류·범위 순서·
// 단위 대상·문자열 규칙·범주 경로 문법·편집 조건 표의 스택 모양과 필드 ID) 둘 다 본다 —
// MetaCompiler를 거치지 않는 발급자(Sparks·수동 등록)가 있기 때문이다(1.1·1.7절).
namespace rocks::detail {

// 레코드 블록 안 편집 메타 배열의 배치다. Validate*가 수·문자열 크기를 세고, Place가 주어진 위치
// 뒤에 배열(블록 구조체·Guid·편집 조건 연산·문자열 view)의 위치를 정해 끝 위치를 돌려준다. 문자열
// byte(textBytes)는 레코드의 문자열 영역에 더한다.
struct EditorMetaBlockLayout {
    usize metas = 0;
    usize guids = 0;
    // enum 거름 값(FieldEditorMeta::allowedValues·excludedValues — EditorMetadata 2.11절) 수다.
    usize values = 0;
    usize ops = 0;
    usize views = 0;
    // 버튼 함수(TypeEditorMeta::buttons) 수다.
    usize buttons = 0;
    usize textBytes = 0;
    usize metaOffset = 0;
    usize guidOffset = 0;
    usize valueOffset = 0;
    usize opOffset = 0;
    usize viewOffset = 0;
    usize buttonOffset = 0;
    // metas 칸 하나의 크기·정렬이다(필드·타입·enum 블록마다 다르다).
    usize metaSize = 0;
    usize metaAlign = 1;

    usize Place(usize offset) noexcept;
};

// fields의 편집 블록을 검사한다(fields는 상속 필드를 포함한 그 타입의 필드 전체 — 편집 조건·
// DisplayAfter의 필드 ID를 여기서 찾는다). 위반은 InvalidArgument, 크기 넘침은 Overflow다.
Result<EditorMetaBlockLayout> ValidateFieldEditorMetas(Span<const FieldSchema> fields) noexcept;

// 검사를 마친 필드 블록을 block(layout으로 배치한 레코드 블록)에 깊게 복사하고 문자열을 text에 이어
// 쓴다. fields는 레코드에 복사한 필드 배열(source와 같은 순서)이고 editor를 복사본으로 바꾼다.
void CopyFieldEditorMetas(const EditorMetaBlockLayout& layout, uint8* block,
                          Span<const FieldSchema> source, FieldSchema* fields,
                          uint8*& text) noexcept;

// field 블록의 enum 거름(EditorMetadata 2.11절)이 대상 enum schema와 맞는지다: Flags 아닌 enum,
// 값마다 숨기지 않은 열거자, 실효 후보가 하나 이상. 블록이나 거름이 없으면 참이다. 거짓이면 원인을
// Object.TypeRegistry Error 로그로 남긴다(등록은 InvalidArgument).
bool ValidateFieldEnumFilter(const FieldSchema& field, const EnumSchema& schema) noexcept;

// 두 필드 블록이 같은지다(둘 다 null이면 같다 — 상속 필드 대조).
bool SameFieldEditorMeta(const FieldEditorMeta* left, const FieldEditorMeta* right) noexcept;

// 타입 블록(null이면 없음)을 검사한다. struct 블록은 표시 문자열만 갖고(범주 목록·플래그·필드
// 숨김·여러 줄 없음), NotPlaceable은 WorldOnly 클래스만이다(typeFlags — TypeFlags 비트,
// EditorMetadata 2.9절). 거부는 원인을 Object.TypeRegistry Error 로그로 남긴다. 선언 순서
// 목록(fieldOrder)의 ID는 모두 fields(그 타입의 필드 표)에 있고 겹치지 않아야 한다. 필드 숨김·여러
// 줄 목록(2.12절)의 ID는 fields의 노출된 필드이고 겹치지 않으며 MaxTypeFieldOverrides 이하이고,
// 여러 줄 대상은 문자열·Text(와 그 컨테이너)다. 버튼은 클래스에만 있고 ID와 이름이 겹치지 않는다.
// 스크립트 타입(TypeFlags::Script)이 아니면 functions(그 타입의 함수 표)에 있는 instance
// 함수이고 매개변수와 값이 없어야 한다.
Result<EditorMetaBlockLayout> ValidateTypeEditorMeta(const TypeEditorMeta* meta,
                                                     Span<const char> typeName, uint32 typeFlags,
                                                     bool isStruct, Span<const FieldSchema> fields,
                                                     Span<const FunctionSchema> functions) noexcept;

// 타입 블록 복사본을 돌려준다(null이면 null — 선언 순서 목록은 layout의 Guid 칸에 복사한다).
const TypeEditorMeta* CopyTypeEditorMeta(const EditorMetaBlockLayout& layout, uint8* block,
                                         const TypeEditorMeta* meta, uint8*& text) noexcept;

// enum 블록(null이면 없음)을 검사한다. enumeratorHelp는 비었거나 enumerators 수와 같아야 한다.
Result<EditorMetaBlockLayout> ValidateEnumEditorMeta(const EnumEditorMeta* meta,
                                                     usize enumerators) noexcept;

// enum 블록 복사본을 돌려준다(null이면 null).
const EnumEditorMeta* CopyEnumEditorMeta(const EditorMetaBlockLayout& layout, uint8* block,
                                         const EnumEditorMeta* meta, uint8*& text) noexcept;

// 범주 경로 문법(UiToolkit 7.3 (d)): 비면 참. 마디는 '|'로 나누고 빈 마디·마디 앞뒤 공백 없음, 마디
// 수 MaxCategoryDepth·마디 MaxCategorySegmentBytes·전체 MaxCategoryBytes 이하, 유효 UTF-8이고 제어
// 문자 없음.
bool IsCategoryPath(Span<const char> path) noexcept;

// 표시 문자열 규칙(EditorMetadata 1.2절): 유효 UTF-8, 제어 문자 없음(allowNewline이면 '\n'만
// 허용), maxBytes 이하.
bool IsDisplayText(Span<const char> text, usize maxBytes, bool allowNewline) noexcept;

} // namespace rocks::detail
