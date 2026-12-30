#pragma once

#include <TraceCapture/TraceCounter.h>

// 번역 누락 Trace 카운터다(Docs/Design/Localization 8.7절, LZ3d3). 표준 counter 채널로 낸다.
//
// - 값은 지금 게시한 언어에서 맞는 번역을 찾지 못한 서로 다른 TextId 수다(방문 횟수가 아니다).
//   TextService가 언어를 게시할 때 그 언어의 누계로 Set하고, 이후 그 언어의 새 TextId마다 1 더한다.
//   원문 언어를 게시하면 0이다.
// - 언어마다 알리는 TextId는 MaxReportedTranslationMisses까지라 값도 그 합까지다.
// - 프로세스 전역이라 TextService가 여럿이면 마지막으로 게시한 서비스의 값이다.
//
// 사용 예(시험·도구):
//   const int64 missing = MissingTranslationsCounter.Value();
namespace rocks {

// "text.translation.missing": 어느 사슬 단계에도 같은 TextId가 없던 문구 수다.
ROCKS_TEXTCATALOG_API extern TraceCounter MissingTranslationsCounter;

// "text.translation.stale": 같은 TextId는 있었으나 원문 revision이 달랐던 문구 수다.
ROCKS_TEXTCATALOG_API extern TraceCounter StaleTranslationsCounter;

} // namespace rocks
