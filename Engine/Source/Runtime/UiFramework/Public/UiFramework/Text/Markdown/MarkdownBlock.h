#pragma once

#include <UiFramework/Text/Markdown/MarkdownAlignment.h>
#include <UiFramework/Text/Markdown/MarkdownBlockKind.h>

namespace rocks::ui {

// 마크다운 블록 하나다(Docs/Design/UiToolkit 28.2절). 문서(MarkdownDocument)가 펼친 목록(연 순서 —
// 부모가 자식보다 앞)으로 가진다. 글은 문서 저장소의 구간이고 MarkdownDocument::Markup·Plain·Slug·
// Language로 읽는다(구간 값은 문서 안에서만 뜻이 있다).
//
// 종류별 값:
//   - Heading: level(1–6), slug(조각 이름 — 28.2절).
//   - CodeBlock: language(md4c lang, 없으면 빈 값).
//   - List: ordered, start(순서 목록 시작 번호), delimiter('.'·')' — 순서 없는 목록은 '-'·'*'·'+').
//   - ListItem: number(순서 목록이면 시작 + 순번), task·checked(작업 항목).
//   - Paragraph: tight(빽빽한 목록 항목이 P 없이 보낸 글 — 블록 간격 없음).
//   - Table: columns(열 수). TableRow: header(머리 줄). TableCell: column·alignment.
// depth는 인용·목록 중첩 깊이(MaxMarkdownDepth에서 멈춘다 — 그 이상 들여쓰기가 늘지 않는다)다.
struct MarkdownBlock {
    MarkdownBlockKind kind = MarkdownBlockKind::Paragraph;
    usize parent = MaxSize;
    uint8 depth = 0;
    uint8 level = 0;
    bool ordered = false;
    bool tight = false;
    bool task = false;
    bool checked = false;
    bool header = false;
    char delimiter = '.';
    uint32 start = 0;
    uint32 number = 0;
    usize columns = 0;
    usize column = 0;
    MarkdownAlignment alignment = MarkdownAlignment::Default;
    // 문서 저장소 안 구간(byte)이다.
    usize markupOffset = 0;
    usize markupLength = 0;
    usize plainOffset = 0;
    usize plainLength = 0;
    usize slugOffset = 0;
    usize slugLength = 0;
    usize languageOffset = 0;
    usize languageLength = 0;
};

} // namespace rocks::ui
