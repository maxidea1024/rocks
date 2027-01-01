#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::ui {

class CodeTokenizer;

// YAML의 구문 토큰기를 만든다(Docs/Design/UiToolkit 53.13.3a절). 키는 Property, 앵커와 별칭과
// 태그는 Type, 문서 경계와 지시자는 Preprocessor다. 여러 줄 글(|, >)은 더 들여 쓴 줄이 끝날 때까지
// String이다. 여러 곳이 하나를 함께 써도 된다. 오류: 할당 실패.
//
// 사용 예:
//   auto tokenizer = MakeYamlTokenizer(allocator);
//   if (tokenizer) { (void)editor->Initialize({.tokenizer = tokenizer.Value()}); }
ROCKS_TOOLELEMENTS_API Result<SharedPtr<const CodeTokenizer>>
MakeYamlTokenizer(Allocator& allocator) noexcept;

} // namespace rocks::ui
