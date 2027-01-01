#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::ui {

class CodeTokenizer;

// JSON과 JSON5의 구문 토큰기를 만든다(Docs/Design/UiToolkit 53.13.3a절). 주석, 작은따옴표, 따옴표
// 없는 키, 16진수, Infinity와 NaN도 읽는다. 엄격한 JSON인지는 가리지 않는다. 키는 Property, 값인
// 글은 String이다. 키와 콜론이 다른 줄에 있으면 키도 String이다. 여러 곳이 하나를 함께 써도 된다.
// 오류: 할당 실패.
//
// 사용 예:
//   auto tokenizer = MakeJsonTokenizer(allocator);
//   if (tokenizer) { (void)editor->Initialize({.tokenizer = tokenizer.Value()}); }
ROCKS_TOOLELEMENTS_API Result<SharedPtr<const CodeTokenizer>>
MakeJsonTokenizer(Allocator& allocator) noexcept;

} // namespace rocks::ui
