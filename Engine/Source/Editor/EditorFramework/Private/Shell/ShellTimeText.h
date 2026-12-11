#pragma once

#include <Core/Error.h>
#include <Core/Time/DateTime.h>

namespace rocks {

class StringBuilderBase;

} // namespace rocks

namespace rocks::editor {

// 셸 화면의 시각 표기다(Docs/Design/RocksStrata 30.4절 8 ST7c3·32장 STD144 — Projects 패널의 연
// 시각, 복구 창의 자동 저장 시각). utc를 지역 시각(DateTime::TryToLocal — 그 날짜의 일광 절약 시간
// 포함)으로 바꿔 분까지 "yyyy-mm-dd hh:mm"으로 out에 붙인다. 지역 변환이 실패하면 Warning을 남기고
// UTC 값에 " UTC"를 붙인다(조용히 바꾸지 않는다). 오류: 할당 실패.
//
// 사용 예:
//   StringBuilder<> text(allocator);
//   if (auto built = AppendShellLocalMinute(text, entry.savedAt); built) { ... text.View() ... }
Result<void> AppendShellLocalMinute(StringBuilderBase& out, DateTime utc) noexcept;

} // namespace rocks::editor
