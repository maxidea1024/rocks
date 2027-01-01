#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>

// 글꼴 라이브러리 프로세스 전역 상태(TextLibraries.cpp)의 모듈 안 접근자다.
namespace rocks::text::detail {

// icuData가 이 모듈이 링크한 ICU 판의 공용 자료인지 본다. 머리와 목록을 읽어 모든 항목의 이름이
// 헤더의 U_ICUDATA_NAME(예: "icudt79l")으로 시작하고 위치가 자료 안인지 확인한다. 읽을 수 없거나
// 잘린 자료, 항목이 없는 자료는 거짓이다. 항목의 내용은 보지 않는다. ICU를 부르지 않으므로
// 초기화 앞뒤 어느 때나 부를 수 있다.
//
// ICU는 판이 다른 자료도 등록을 받아 주고 나중에 항목을 찾지 못한다. 그래서 등록하기 전에 본다.
ROCKS_TEXTLAYOUTBACKEND_API bool MatchesLinkedIcu(Span<const uint8> icuData) noexcept;

// InitializeTextLibraries의 본체다.
Result<void> Initialize(Span<const uint8> icuData) noexcept;

// Initialize가 성공했으면 true다.
bool IsInitialized() noexcept;

} // namespace rocks::text::detail
