#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Localization/CultureOptionsSource.h>

// 언어 후보 함수의 공통 구현이다(Docs/Design/Localization 8.4절 LZ5e2·LZ5e5a2 —
// PreviewCultureOptions·EditorCultureOptions). 출처 칸은 각 클래스가 셸 스레드 전용 정적 값으로
// 쥔다.
namespace rocks::editor {

// 후보다: 원문 언어 태그(en)를 먼저 두고 그 뒤 slot 출처의 언어들이다(출처가 준 원문 언어 태그는
// 빼서 한 번만). 출처가 없거나 실패하면 원문 언어 하나다. 배열은 후보 전용 프로세스 allocator다.
// 할당 실패면 Error 로그(listName — "editor language" 꼴) 뒤 그때까지 채운 것이다.
Array<String> ListCultureOptions(const CultureOptionsSource& slot, StringView listName) noexcept;

// 표기 데이터가 있는 모든 언어 후보다(CultureRules::ListCultures — 8.8절). 배열과 할당 실패는
// ListCultureOptions와 같다.
Array<String> ListFormatCultureOptions(StringView listName) noexcept;

// slot에 source를 건다. 오류: list가 null InvalidArgument, 이미 걸려 있음 AlreadyExists.
Result<void> AttachCultureOptions(CultureOptionsSource& slot,
                                  const CultureOptionsSource& source) noexcept;

} // namespace rocks::editor
