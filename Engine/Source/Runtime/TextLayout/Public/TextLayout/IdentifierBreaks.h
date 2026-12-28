#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks::text {

// offset이 식별자(에셋 이름 같은 CamelCase·밑줄 이름)를 두 줄로 나눠도 되는 자리인가다(UE
// FCamelCaseBreakIterator). 소문자 뒤의 대문자 앞, 새 단어를 여는 대문자 앞, 숫자와 글자가 아닌
// ASCII 글자의 앞뒤다: "MyICUBreaker_Ext" → My | ICU | Breaker | _ | Ext, "D3D11Func" →
// D3D11 | Func.
//
// 공백 옆은 거짓이다(공백 뒤에서 나누는 것은 보통 줄바꿈 규칙이 한다). ASCII가 아닌 글자는
// 소문자처럼 본다. offset은 UTF-8 글자의 경계다. 맨 앞, 맨 끝, 범위 밖은 거짓이다.
//
// 사용 예:
//   text::IsIdentifierBreak("StaticMesh", 6); // 참: Static | Mesh
ROCKS_TEXTLAYOUT_API bool IsIdentifierBreak(StringView utf8, usize offset) noexcept;

} // namespace rocks::text
