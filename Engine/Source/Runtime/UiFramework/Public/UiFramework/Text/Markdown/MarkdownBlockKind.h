#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 마크다운 블록 종류다(Docs/Design/UiToolkit 28.2절 — md4c MD_BLOCKTYPE 중 화면에 쓰는 것).
// 글자 블록(Paragraph·Heading·CodeBlock·TableCell)은 RichText 마크업을 가진다. 빽빽한 목록 항목의
// 글은 암시 Paragraph(tight)가 담는다.
enum class MarkdownBlockKind : uint8 {
    Paragraph,
    Heading,
    CodeBlock,
    Quote,
    List,
    ListItem,
    ThematicBreak,
    Table,
    TableRow,
    TableCell
};

} // namespace rocks::ui
