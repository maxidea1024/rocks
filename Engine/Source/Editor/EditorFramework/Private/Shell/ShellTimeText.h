#pragma once

#include <Core/Time/DateTime.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 셸 화면의 시각 문구다(Docs/Design/RocksStrata 30.4절 8 ST7c3·32장 STD144 — Projects 패널의 연
// 시각, 복구 창의 자동 저장 시각). utc를 보는 사람의 지역 시각과 언어 표기로 보인다(현지화 5.7절
// LZ8 — en "Dec 24, 2026 7:17 PM"). 지역 시각으로 바꾸지 못하면 해석이 UTC로 쓰고 " UTC"를 붙인다.
//
// 사용 예:
//   content.opened = MakeShellTimeText(entry.openedUtc);
Text MakeShellTimeText(DateTime utc) noexcept;

} // namespace rocks::editor
