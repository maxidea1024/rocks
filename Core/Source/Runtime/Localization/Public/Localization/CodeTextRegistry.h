#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// 코드 문구 등록부다(Docs/Design/Localization 4.9절). 코드 문구 키 → 지금 원문(원문 언어)이다.
// 저장된 CodeLiteral을 읽을 때(Text::CodeLiteral) 이 프로세스가 아직 바꾸지 않은 Loc의 지금 원문을
// 찾는다. 데이터는 원문 언어 데이터다: 개발 중에는 원문 언어 JSON5(7.1절)를 호스트 TextService가
// 읽어 넘긴다(TextCatalog TextService::FillCodeTextRegistry — 7.3절 LZ3h4). 쿠킹한 게임은 원문
// 언어 이진 catalog(코드 키 → 원문)로 채운다(SetCodeTextRegistryFromCatalog — CatalogBinary.h,
// 7.6절 LZ5b1b).
namespace rocks {

// 등록부 항목 하나다. 둘 다 등록하는 동안만 빌린다(등록부가 복사한다).
struct CodeTextSource {
    StringView key;
    StringView source;
};

// 등록부를 entries로 통째 바꾼다(원문 언어 데이터를 다시 읽을 때 — 이전 항목은 버린다). 전부 받거나
// 아무것도 바꾸지 않는다. 오류: 키 문법(IsValidTextKey) 위반이나 원문이 비었거나 NUL이 있거나
// MaxTextLiteralBytes를 넘음 InvalidArgument, 잘못된 UTF-8은 그 검사 오류, 같은 키가 두 번
// AlreadyExists. 할당 실패는 Fatal이다(문구 allocator — 4.8절). 여러 스레드에서 불러도 된다(읽기와
// 함께).
//
// 사용 예:
//   const CodeTextSource entries[] = {{"Item.DefaultName", "Unnamed Item"}};
//   if (auto set = SetCodeTextRegistry(Span<const CodeTextSource>(entries)); !set) { ... }
ROCKS_LOCALIZATION_API Result<void>
SetCodeTextRegistry(Span<const CodeTextSource> entries) noexcept;

// 등록부를 비운다(원문 언어 데이터를 읽기 전 상태로 — 못 찾은 키가 다시 Warning이다).
ROCKS_LOCALIZATION_API void ClearCodeTextRegistry() noexcept;

// 등록된 항목 수다.
ROCKS_LOCALIZATION_API usize CodeTextRegistrySize() noexcept;

} // namespace rocks
