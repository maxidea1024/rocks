#pragma once

#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>

// 편집 메타데이터 표시 문자열 조회다(Docs/Design/EditorMetadata 1.3·1.4절). Inspector·선택 목록·
// 프로젝트 설정이 필드·타입 표시 문자열을 이 함수들로만 읽는다(블록을 직접 해석하지 않게). 지금은
// 영어 원문을 돌려주고, 현지화(Localization LZ5)가 들어오면 이 함수들이 번역 Text를 돌려주도록
// 바뀐다 — 호출처는 그대로다. 현지화 키(TextId)는 Localization 6장(06-Sources.ko.md 36-37행)이
// 정한다.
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

// 필드 표시 이름을 out에 쓴다: displayName이 있으면 그것, 없으면 실효 도구 이름의
// DefaultDisplayName이다. 오류: 할당 실패.
ROCKS_OBJECTRUNTIME_API Result<void> FieldDisplayName(const FieldSchema& field,
                                                      String& out) noexcept;

// 타입 표시 이름을 out(덮어쓴다)에 쓴다: 편집 블록 DisplayName이 있으면 그것, 없으면 도구
// 이름(없으면 이름)의 DefaultDisplayName이다(EditorMetadata 1.4절). Inspector 범주·후보 이름과 설정
// 화면 절 이름(RocksStrata 31장 STD128)이 쓴다. 오류: 할당 실패.
//
// 사용 예:
//   TypeDisplayName(GeneratedType<PhysicsSettings>::Schema(), name);   // "Physics Settings"
ROCKS_OBJECTRUNTIME_API Result<void> TypeDisplayName(const TypeSchema& schema,
                                                     String& out) noexcept;

// 타입 도움말(편집 블록 Help — 없으면 빈 값)이다. 설정 화면 절 설명이 쓴다.
ROCKS_OBJECTRUNTIME_API StringView TypeHelpText(const TypeSchema& schema) noexcept;

// 필드 도움말(편집 블록 Help — 없으면 빈 값)이다.
ROCKS_OBJECTRUNTIME_API StringView FieldHelpText(const FieldSchema& field) noexcept;

// 필드 범주 경로(편집 블록 Category — 없으면 빈 값)다.
ROCKS_OBJECTRUNTIME_API StringView FieldCategoryText(const FieldSchema& field) noexcept;

} // namespace rocks
