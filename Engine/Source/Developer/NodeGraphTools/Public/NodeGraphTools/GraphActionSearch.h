#pragma once

#include <Core/Optional.h>
#include <NodeGraphTools/GraphActionSearchText.h>
#include <NodeGraphTools/GraphActionTerms.h>

// 노드 메뉴 검색 점수다(Docs/Design/NodeGraph 11.4절 NG5e 세부 GD-V47 — UE
// SGraphActionMenu::ScoreAndAddActions·UEdGraphSchema::GetActionFilteredWeight). 검색어와 항목 글은
// 단순 case folding한 단어 목록으로 바꿔 둔다(메뉴는 항목마다 한 번 만들고 검색어가 바뀔 때마다
// 점수만 다시 낸다).
//
// 사용 예:
//   GraphActionTerms terms(allocator);
//   if (auto parsed = terms.Parse(filterText); !parsed) { ... }
//   GraphActionSearchText text(allocator);
//   if (auto built = text.Build(entry); !built) { ... }
//   const Optional<int64> score = ScoreGraphAction(text, terms);   // 비면 걸러진다
namespace rocks::nodegraph {

// 검색어 하나가 검색 글 어딘가에 있을 때 더하는 점수다(UE GetActionFilteredWeight +2).
inline constexpr int64 GraphActionSearchTextBonus = 2;
// 목록별 가중이다(UE ContextMenuConsoleVariables — 분류는 UE 의도값 1, GD-V47 (나)).
inline constexpr int64 GraphActionKeywordWeight = 4;
inline constexpr int64 GraphActionDescriptionWeight = 10;
inline constexpr int64 GraphActionTitleWeight = 1;
inline constexpr int64 GraphActionCategoryWeight = 1;
// 목록 첫 단어가 검색어로 시작할 때의 배수다(UE WholeMatchLocalizedWeightMultiplier 3).
inline constexpr int64 GraphActionWholeMatchMultiplier = 3;
// 온전 일치 비율 보정의 기준이다(UE (100 / 단어 수) × 온전 일치 수).
inline constexpr int64 GraphActionPercentBase = 100;

// text의 검색 점수다(GD-V47 식). 검색어가 하나라도 검색 글에 없으면 빈 값(걸러짐), 검색어가 없으면
// 0이다.
ROCKS_NODEGRAPHTOOLS_API Optional<int64> ScoreGraphAction(const GraphActionSearchText& text,
                                                          const GraphActionTerms& terms) noexcept;

} // namespace rocks::nodegraph
