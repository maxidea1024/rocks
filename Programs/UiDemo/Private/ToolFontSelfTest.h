#pragma once

#include <Core/Memory/Allocator.h>
#include <ToolFontSet/ToolFontSet.h>

namespace rocks::ui {

// 도구 글꼴 조합 self-test다(Docs/Design/UiToolkit 33.14절 4항). fonts의 조합 글꼴을 새 backend로
// 풀어 글자마다 고른 face의 family와 글리프를 본다: CJK 한자·가나는 대체 typeface
// DroidSansFallback, 박스 그리기·전각은 보조 DroidSansFallback, 한글은 NanumGothic, 라틴은
// Roboto다. 텍스트 라이브러리(InitializeTextLibraries)가 준비된 뒤 부른다. 성공이면 0, 실패면
// ToolFontFallbackFailed(294)와 원인 Error 로그다.
int VerifyToolFontFallback(Allocator& allocator, const ToolFontSet& fonts) noexcept;

} // namespace rocks::ui
