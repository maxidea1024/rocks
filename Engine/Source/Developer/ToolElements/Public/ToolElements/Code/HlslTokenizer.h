#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::ui {

class CodeTokenizer;

// HLSL의 구문 토큰기를 만든다(Docs/Design/UiToolkit 53.13.3절 — UE FHLSLSyntaxTokenizer). 여러 코드
// 편집기가 하나를 함께 써도 된다. 오류: 할당 실패.
//
// 사용 예:
//   auto tokenizer = MakeHlslTokenizer(allocator);
//   if (tokenizer) { (void)editor->Initialize({.tokenizer = tokenizer.Value(), .readOnly = true});
//   }
ROCKS_TOOLELEMENTS_API Result<SharedPtr<const CodeTokenizer>>
MakeHlslTokenizer(Allocator& allocator) noexcept;

} // namespace rocks::ui
