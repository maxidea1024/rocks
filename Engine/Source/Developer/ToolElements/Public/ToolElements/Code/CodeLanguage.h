#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

class CodeTokenizer;

// 언어 이름이나 확장자(점 없이)의 구문 토큰기를 만든다(Docs/Design/UiToolkit 53.13.3a절). ASCII
// 대소문자를 가리지 않는다. 아는 이름은 json·jsonc·json5, yaml·yml, hlsl, c·h·cpp·hpp·c++,
// cs·csharp·c#이다. 모르는 이름이면 성공이고 빈 값이다. 오류: 할당 실패.
//
// 사용 예(마크다운 코드 블록의 언어):
//   auto tokenizer = MakeCodeTokenizer(allocator, "json");
//   if (tokenizer && tokenizer.Value()) { ... }
ROCKS_TOOLELEMENTS_API Result<SharedPtr<const CodeTokenizer>>
MakeCodeTokenizer(Allocator& allocator, StringView language) noexcept;

} // namespace rocks::ui
