#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 마크다운 블록 종류다(Docs/Design/UiToolkit 28.2절 — md4c MD_BLOCKTYPE 중 화면에 쓰는 것).
// 글자 블록(Paragraph·Heading·CodeBlock·TableCell, 그리고 글을 직접 담은 ListItem)은 RichText
// 마크업을 가진다.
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
