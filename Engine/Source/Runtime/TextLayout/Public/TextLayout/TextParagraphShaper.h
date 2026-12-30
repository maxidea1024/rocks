#pragma once

#include <TextLayout/ParagraphRun.h>
#include <TextLayout/ParagraphShapingOptions.h>
#include <TextLayout/ShapedParagraph.h>
#include <TextLayout/TextBackend.h>

// 글꼴이 섞인 문단 셰이핑이다(Docs/Design/UiToolkit 27.6절 — 셰이퍼마다 따로 짜지 않는 공용 함수).
//
// 규칙:
//   - grapheme·줄바꿈 경계와 BiDi는 문단 전체로 한 번 찾는다(run을 넘는 단어·방향이 맞다).
//   - 글자 run 경계가 grapheme 안에 떨어지면 그 grapheme 시작으로 옮긴다(결합 글자를 나누지
//   않는다).
//   - 세그먼트 = 글자 run ∩ BiDi run. 방향을 고정해 셰이핑하고 HarfBuzz에 문단 전체를 문맥으로
//   준다.
//   - 객체 run은 U+FFFC 한 클러스터(글리프 없음)이고 앞뒤에 줄바꿈 기회를 둔다. 객체 뒤의 결합
//     문자는 독립 클러스터다.
//   - 강제 줄바꿈(\n, CRLF는 한 클러스터)은 글리프·폭이 없다.
//
// 사용 예:
//   const text::ParagraphRun runs[] = {{.byteEnd = 6, .typeface = "Bold", .size = 13},
//                                      {.byteEnd = 11, .typeface = "Regular", .size = 10}};
//   text::ShapedParagraph shaped(allocator);
//   auto made = text::ShapeParagraphRuns(backend, *font, "Hello world", runs,
//                                        {.defaultTypeface = "Regular", .defaultSize = 10},
//                                        shaped);
//
// 오류: 잘못된 UTF-8·run(byteEnd가 오름차순이 아니거나 끝이 원문 길이와 다름, 크기 0 이하, 객체
// run이 U+FFFC 하나가 아님, 객체 값이 비유한·음수 폭·ascent + descent < 0, run의 글꼴이 다른
// FontFaceCache의 것)·기본 크기 0 이하는
// InvalidArgument, 글꼴 metrics를 얻을 face가 없으면 NotFound, backend 오류는 그 오류다.
namespace rocks::text {

ROCKS_TEXTLAYOUT_API Result<void> ShapeParagraphRuns(TextBackend& backend,
                                                     ResolvedCompositeFont& font, StringView utf8,
                                                     Span<const ParagraphRun> runs,
                                                     const ParagraphShapingOptions& options,
                                                     ShapedParagraph& out) noexcept;

} // namespace rocks::text
