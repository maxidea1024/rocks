// MarkdownView의 배치와 장식 그리기다(Docs/Design/UiToolkit 28.3절). 블록은 문서 순서(부모가 앞)로
// 한 번 돌며 쌓는다(재귀 없음). 들여쓰기는 부모 값에 인용·목록 표지 열을 더한다.
#include <UiFramework/Text/Markdown/MarkdownView.h>

#include <Core/Diagnostics/Log.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Controls/Button.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogMarkdownLayout{"UiFramework.Markdown"};
// 아래 선을 긋는 제목 수준(H1·H2 — GitHub)이다.
constexpr uint8 MarkdownRuledHeadingLevels = 2;
// 표 열 최소 폭(가장 긴 단어 — 단어 정책으로 잰다)을 재는 폭과, 줄바꿈 없는 폭을 재는 폭이다.
constexpr float MarkdownMinimumMeasure = 1.0f;
constexpr float MarkdownUnboundedWidth = 1.0e6f;
// 순서 없는 표지 도형은 깊이마다 채운 원 → 빈 원 → 채운 사각을 돈다(GitHub disc·circle·square).
constexpr usize MarkdownBulletShapes = 3;
// 작업 항목 체크 표시 아이콘이다.
constexpr StringView MarkdownTaskCheckIcon = "CoreWidgets/CheckBox/Check";
// 코드 복사 단추의 한 변과 블록 모서리까지의 거리다.
constexpr float MarkdownCopyButtonSize = 22.0f;
constexpr float CopyButtonInset = 4.0f;
// 빈 원·체크 상자 테두리 두께다.
constexpr float MarkdownOutlineWidth = 1.0f;

bool IsFlowBlock(MarkdownBlockKind kind) noexcept {
    return kind == MarkdownBlockKind::Paragraph || kind == MarkdownBlockKind::Heading ||
           kind == MarkdownBlockKind::CodeBlock || kind == MarkdownBlockKind::ThematicBreak ||
           kind == MarkdownBlockKind::Table;
}

// 바탕이나 선을 두른 블록인지다.
bool IsFramedBlock(MarkdownBlockKind kind) noexcept {
    return kind == MarkdownBlockKind::CodeBlock || kind == MarkdownBlockKind::ThematicBreak ||
           kind == MarkdownBlockKind::Table;
}

Box2<float> Union(const Box2<float>& a, const Box2<float>& b) noexcept {
    return Box2<float>({math::Min(a.min.x, b.min.x), math::Min(a.min.y, b.min.y)},
                       {math::Max(a.max.x, b.max.x), math::Max(a.max.y, b.max.y)});
}

} // namespace

usize MarkdownView::NearestListItem(usize index) const noexcept {
    const Span<const MarkdownBlock> blocks = document_->Blocks();
    for (usize parent = blocks[index].parent; parent != MarkdownDocument::NoParent;
         parent = blocks[parent].parent) {
        if (blocks[parent].kind == MarkdownBlockKind::ListItem) {
            return parent;
        }
    }

    return MarkdownDocument::NoParent;
}

float MarkdownView::SpacingBefore(usize index, usize previous) const noexcept {
    const Span<const MarkdownBlock> blocks = document_->Blocks();
    const usize item = NearestListItem(index);
    const bool tight = item != MarkdownDocument::NoParent &&
                       blocks[item].parent != MarkdownDocument::NoParent &&
                       blocks[blocks[item].parent].tight;
    // 빽빽한 목록: 같은 항목 안은 붙이고, 항목 사이는 항목 간격이다. 바탕이나 선이 있는 블록 뒤는
    // 목록이어도 떨어뜨린다(글끼리의 간격으로는 붙어 보인다).
    if (tight && item == NearestListItem(previous)) {
        return 0;
    }

    if (tight && !IsFramedBlock(blocks[previous].kind)) {
        return style_.itemSpacing;
    }

    return blocks[index].kind == MarkdownBlockKind::Heading ? style_.headingSpacing
                                                            : style_.blockSpacing;
}

float MarkdownView::LayoutTable(usize table, float x, float y, float width, bool apply,
                                float& tableWidth) noexcept {
    const Span<const MarkdownBlock> blocks = document_->Blocks();
    const usize columns = blocks[table].columns;
    const float padH = style_.cellPadding.x + style_.cellPadding.z;
    const float padV = style_.cellPadding.y + style_.cellPadding.w;
    tableWidth = 0;
    if (columns == 0) {
        return 0;
    }

    if (!columnMin_.TryResize(columns) || !columnMax_.TryResize(columns) ||
        !columnWidth_.TryResize(columns)) {
        Log::Warning(LogMarkdownLayout,
                     "A markdown table with {Columns} columns could not be laid out", columns);
        return 0;
    }

    for (usize c = 0; c < columns; ++c) {
        columnMin_[c] = padH;
        columnMax_[c] = padH;
    }

    // CSS auto 열 폭(28.3절): 열마다 최소(가장 긴 단어)·최대(줄바꿈 없음) 폭을 잰다.
    const usize end = records_[table].subtreeEnd;
    for (usize i = table + 1; i < end; ++i) {
        const MarkdownBlock& block = blocks[i];
        if (block.kind != MarkdownBlockKind::TableCell || block.column >= columns ||
            !records_[i].text) {
            continue;
        }

        // 레이블을 바꾸지 않는 측정이다(배치마다 줄을 다시 나눠 무효화가 되풀이되지 않게).
        const RichText& text = *records_[i].text;
        const float shortest =
            text.MeasureText(MarkdownMinimumMeasure, text::TextWrapPolicy::Word).x + padH;
        const float longest = text.MeasureText(MarkdownUnboundedWidth).x + padH;
        columnMin_[block.column] = math::Max(columnMin_[block.column], shortest);
        columnMax_[block.column] = math::Max(columnMax_[block.column], longest);
    }

    float sumMin = 0;
    float sumMax = 0;
    for (usize c = 0; c < columns; ++c) {
        sumMin += columnMin_[c];
        sumMax += columnMax_[c];
    }

    for (usize c = 0; c < columns; ++c) {
        if (sumMax <= width) {
            columnWidth_[c] = columnMax_[c];
        } else if (sumMin < width && sumMax > sumMin) {
            // 남는 폭을 (최대 − 최소) 비례로 나눈다.
            const float extra =
                (width - sumMin) * (columnMax_[c] - columnMin_[c]) / (sumMax - sumMin);
            columnWidth_[c] = columnMin_[c] + extra;
        } else {
            // 최소 합보다 좁으면 최소로 두고 표 오른쪽이 넘친다(뷰 경계에서 잘린다).
            columnWidth_[c] = columnMin_[c];
        }

        tableWidth += columnWidth_[c];
    }

    // 줄마다 바탕을 그리는 표는 남는 폭을 열에 고르게 나눠 줄 끝까지 넓힌다.
    if (style_.tableRows && tableWidth < width) {
        const float extra = (width - tableWidth) / static_cast<float>(columns);
        for (usize c = 0; c < columns; ++c) {
            columnWidth_[c] += extra;
        }

        tableWidth = width;
    }

    const float rowGap = style_.tableRows ? style_.tableRowGap : 0.0f;
    // 줄마다 셀 높이의 최댓값이 줄 높이다.
    float rowY = y;
    for (usize i = table + 1; i < end; ++i) {
        if (blocks[i].kind != MarkdownBlockKind::TableRow) {
            continue;
        }

        const usize rowEnd = records_[i].subtreeEnd;
        float rowHeight = padV;
        for (usize j = i + 1; j < rowEnd; ++j) {
            if (blocks[j].kind == MarkdownBlockKind::TableCell && blocks[j].column < columns &&
                records_[j].text) {
                const float inner = math::Max(0.0f, columnWidth_[blocks[j].column] - padH);
                rowHeight = math::Max(rowHeight, records_[j].text->MeasureText(inner).y + padV);
            }
        }

        if (apply) {
            records_[i].bounds = Box2<float>({x, rowY}, {x + tableWidth, rowY + rowHeight});
            records_[i].placed = true;
            float cellX = x;
            usize nextColumn = 0;
            for (usize j = i + 1; j < rowEnd; ++j) {
                if (blocks[j].kind != MarkdownBlockKind::TableCell || blocks[j].column >= columns) {
                    continue;
                }

                for (; nextColumn < blocks[j].column; ++nextColumn) {
                    cellX += columnWidth_[nextColumn];
                }

                const float cellWidth = columnWidth_[blocks[j].column];
                records_[j].bounds =
                    Box2<float>({cellX, rowY}, {cellX + cellWidth, rowY + rowHeight});
                records_[j].placed = true;
                if (records_[j].text) {
                    const Vec2 size{math::Max(0.0f, cellWidth - padH),
                                    math::Max(0.0f, rowHeight - padV)};
                    ArrangeBlockText(j, {cellX + style_.cellPadding.x, rowY + style_.cellPadding.y},
                                     size);
                }

                cellX += cellWidth;
                ++nextColumn;
            }
        }

        rowY += rowHeight + rowGap;
    }

    return math::Max(0.0f, rowY - y - rowGap);
}

void MarkdownView::ArrangeBlockText(usize index, Vec2 origin, Vec2 size) noexcept {
    BlockRecord& record = records_[index];
    record.textOrigin = origin;
    auto arranged = record.text->ArrangeIfNeeded(
        GetGeometry().MakeChild(size, {1, 0, 0, 1, origin.x, origin.y}, {}, {}));
    if (!arranged) {
        Log::Warning(LogMarkdownLayout, "A markdown block could not be arranged: {Error}",
                     ErrorCodeName(arranged.Error()));
    }
}

void MarkdownView::ArrangeCopyButton(usize index, Vec2 origin) noexcept {
    const Vec2 size{MarkdownCopyButtonSize, MarkdownCopyButtonSize};
    auto arranged = records_[index].copy->ArrangeIfNeeded(
        GetGeometry().MakeChild(size, {1, 0, 0, 1, origin.x, origin.y}, {}, {}));
    if (!arranged) {
        Log::Warning(LogMarkdownLayout, "A code copy button could not be arranged: {Error}",
                     ErrorCodeName(arranged.Error()));
    }
}

void MarkdownView::ArrangeTableFooter(usize index, Vec2 origin) noexcept {
    Element& footer = *records_[index].footer;
    auto arranged = footer.ArrangeIfNeeded(
        GetGeometry().MakeChild(footer.GetDesiredSize(), {1, 0, 0, 1, origin.x, origin.y}, {}, {}));
    if (!arranged) {
        Log::Warning(LogMarkdownLayout, "A table footer could not be arranged: {Error}",
                     ErrorCodeName(arranged.Error()));
    }
}

Vec2 MarkdownView::LayoutBlocks(float width, bool apply) noexcept {
    if (!document_) {
        return {};
    }

    const Span<const MarkdownBlock> blocks = document_->Blocks();
    float y = 0;
    float right = 0;
    // 앞에 놓은 흐름 블록이다.
    usize previous = MarkdownDocument::NoParent;
    // 측정만 할 때(apply 거짓)는 지난 배치 상자를 지우지 않는다(그리기가 쓴다).
    for (BlockRecord& record : records_) {
        if (apply) {
            record.placed = false;
            record.markerPlaced = false;
        }
    }

    // 표지 열 폭: 목록마다 그 목록 표지들의 최대 폭(28.3절).
    for (usize i = 0; i < blocks.Size(); ++i) {
        if (blocks[i].kind != MarkdownBlockKind::List) {
            continue;
        }

        float column = style_.listMinMarkerWidth;
        for (usize j = i + 1; j < records_[i].subtreeEnd; ++j) {
            if (blocks[j].parent == i) {
                if (records_[j].marker) {
                    column = math::Max(column, records_[j].marker->GetDesiredSize().x);
                }

                if (blocks[j].task) {
                    column = math::Max(column, style_.taskBoxSize);
                }
            }
        }

        records_[i].markerColumn = column + style_.listMarkerGap;
    }

    for (usize i = 0; i < blocks.Size();) {
        const MarkdownBlock& block = blocks[i];
        BlockRecord& record = records_[i];
        // 들여쓰기: 인용은 깊이가 늘 때만, 목록 항목 안은 그 목록의 표지 열만큼 더한다.
        float indent = 0;
        if (block.parent != MarkdownDocument::NoParent) {
            const MarkdownBlock& parent = blocks[block.parent];
            indent = records_[block.parent].indent;
            if (parent.kind == MarkdownBlockKind::Quote && block.depth > parent.depth) {
                indent += style_.quoteIndent;
            } else if (parent.kind == MarkdownBlockKind::ListItem &&
                       parent.parent != MarkdownDocument::NoParent &&
                       parent.depth > blocks[parent.parent].depth) {
                indent += records_[parent.parent].markerColumn;
            }
        }

        record.indent = indent;
        if (!IsFlowBlock(block.kind)) {
            ++i;
            continue;
        }

        y += previous == MarkdownDocument::NoParent ? 0.0f : SpacingBefore(i, previous);
        previous = i;
        const float available = math::Max(0.0f, width - indent);
        float height = 0;
        float blockWidth = available;
        Vec2 measured{};
        switch (block.kind) {
        case MarkdownBlockKind::Heading:
            measured = record.text ? record.text->MeasureText(available) : Vec2{};
            height = measured.y;
            if (block.level <= MarkdownRuledHeadingLevels) {
                height += style_.headingRule + style_.ruleThickness;
            }

            break;
        case MarkdownBlockKind::CodeBlock: {
            const float copy = record.copy ? MarkdownCopyButtonSize : 0.0f;
            const float inner = math::Max(0.0f, available - style_.codePadding * 2 - copy);
            measured = record.text ? record.text->MeasureText(inner) : Vec2{};
            height = math::Max(measured.y, copy) + style_.codePadding * 2;
            break;
        }
        case MarkdownBlockKind::ThematicBreak:
            height = style_.ruleThickness;
            break;
        case MarkdownBlockKind::Table:
            height = LayoutTable(i, indent, y, available, apply, blockWidth);
            break;
        default:
            measured = record.text ? record.text->MeasureText(available) : Vec2{};
            height = measured.y;
            break;
        }

        // 문단은 글 폭, 코드 바탕·제목 선·구분선은 줄 끝까지다.
        if (block.kind == MarkdownBlockKind::Paragraph) {
            blockWidth = math::Min(available, measured.x);
        }

        if (apply) {
            record.bounds = Box2<float>({indent, y}, {indent + blockWidth, y + height});
            record.placed = true;
            if (record.text) {
                const float pad =
                    block.kind == MarkdownBlockKind::CodeBlock ? style_.codePadding : 0.0f;
                const float rule = block.kind == MarkdownBlockKind::Heading &&
                                           block.level <= MarkdownRuledHeadingLevels
                                       ? style_.headingRule + style_.ruleThickness
                                       : 0.0f;
                const float copy = record.copy ? MarkdownCopyButtonSize : 0.0f;
                const Vec2 size{math::Max(0.0f, available - pad * 2 - copy),
                                math::Max(0.0f, height - pad * 2 - rule)};
                ArrangeBlockText(i, {indent + pad, y + pad}, size);
            }

            if (record.copy) {
                ArrangeCopyButton(i, {indent + available - MarkdownCopyButtonSize - CopyButtonInset,
                                      y + CopyButtonInset});
            }
        }

        right = math::Max(right, indent + blockWidth);
        y += height;
        if (record.footer) {
            y += style_.itemSpacing;
            if (apply) {
                ArrangeTableFooter(i, {indent, y});
            }

            const Vec2 size = record.footer->GetDesiredSize();
            right = math::Max(right, indent + size.x);
            y += size.y;
        }

        // 표는 하위 블록을 LayoutTable이 놓았다.
        i = block.kind == MarkdownBlockKind::Table ? record.subtreeEnd : i + 1;
    }

    if (apply) {
        // 담는 블록(인용·목록·항목)의 상자는 자식 상자를 합친 것이다(뒤에서부터).
        for (usize i = blocks.Size(); i > 0; --i) {
            const usize parent = blocks[i - 1].parent;
            if (!records_[i - 1].placed || parent == MarkdownDocument::NoParent ||
                IsFlowBlock(blocks[parent].kind)) {
                continue;
            }

            BlockRecord& container = records_[parent];
            Box2<float> child = records_[i - 1].bounds;
            if (blocks[parent].kind == MarkdownBlockKind::Quote ||
                blocks[parent].kind == MarkdownBlockKind::ListItem ||
                blocks[parent].kind == MarkdownBlockKind::List) {
                child.min.x = container.indent;
            }

            container.bounds = container.placed ? Union(container.bounds, child) : child;
            container.placed = true;
        }

        PlaceMarkers(apply);
    }

    return {right, y};
}

void MarkdownView::PlaceMarkers(bool) noexcept {
    const Span<const MarkdownBlock> blocks = document_->Blocks();
    for (usize i = 0; i < blocks.Size(); ++i) {
        if (blocks[i].kind != MarkdownBlockKind::ListItem) {
            continue;
        }

        // 표지는 항목 첫 글자 블록의 첫 줄 기준선에 맞춘다(28.3절).
        usize first = MaxSize;
        for (usize j = i + 1; j < records_[i].subtreeEnd; ++j) {
            if (records_[j].text && records_[j].placed) {
                first = j;
                break;
            }
        }

        if (first == MaxSize) {
            continue;
        }

        // 글 원점은 배치 때 기록한 로컬 값이다(창 좌표의 차이에는 배율이 곱해져 있다).
        const RichText& text = *records_[first].text;
        const auto lines = text.Label()->Layout().Lines();
        const float top = records_[first].textOrigin.y;
        const float lineTop = top + (lines.IsEmpty() ? 0.0f : lines[0].y);
        const float lineHeight = lines.IsEmpty() ? text.GetDesiredSize().y : lines[0].height;
        const float baseline = lineTop + (lines.IsEmpty() ? lineHeight : lines[0].baseline);
        const float x = records_[i].indent;
        BlockRecord& record = records_[i];
        if (record.marker) {
            const Vec2 size = record.marker->GetDesiredSize();
            const auto markerLines = record.marker->Label()->Layout().Lines();
            const float markerBaseline =
                markerLines.IsEmpty() ? size.y : markerLines[0].y + markerLines[0].baseline;
            record.markerBounds = Box2<float>({x, baseline - markerBaseline},
                                              {x + size.x, baseline - markerBaseline + size.y});
            if (auto arranged = record.marker->ArrangeIfNeeded(GetGeometry().MakeChild(
                    size, {1, 0, 0, 1, record.markerBounds.min.x, record.markerBounds.min.y}, {},
                    {}));
                !arranged) {
                Log::Warning(LogMarkdownLayout,
                             "A markdown list marker could not be arranged: {Error}",
                             ErrorCodeName(arranged.Error()));
            }
        } else {
            const float size = blocks[i].task ? style_.taskBoxSize : style_.bulletSize;
            const float centerY = lineTop + lineHeight * 0.5f;
            record.markerBounds =
                Box2<float>({x, centerY - size * 0.5f}, {x + size, centerY + size * 0.5f});
        }

        record.markerPlaced = true;
    }
}

Vec2 MarkdownView::ComputeDesiredSize(float) const noexcept {
    // 마지막 배치 폭 기준 크기다(처음엔 줄바꿈 없는 크기 — TextLabel 규칙, 28.3절).
    if (arrangedWidth_ > 0) {
        return arrangedSize_;
    }

    return const_cast<MarkdownView*>(this)->LayoutBlocks(MarkdownUnboundedWidth, false);
}

Vec2 MarkdownView::MeasureForWidth(float width) noexcept {
    return LayoutBlocks(math::Max(0.0f, width), false);
}

Result<void> MarkdownView::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    const float width = geometry.size.x;
    const Vec2 size = LayoutBlocks(width, true);
    // 폭이 바뀌어 높이가 달라지면 다음 측정이 새 높이를 보게 한다(ScrollView 범위 — 28.3절).
    if (width != arrangedWidth_ || size.y != arrangedSize_.y) {
        arrangedWidth_ = width;
        arrangedSize_ = {math::Min(size.x, width), size.y};
        InvalidateLayout();
    }

    return Result<void>::Success();
}

Result<void> MarkdownView::PaintMarker(PaintList& list, int32 layer, usize index) const noexcept {
    const Span<const MarkdownBlock> blocks = document_->Blocks();
    const MarkdownBlock& item = blocks[index];
    const BlockRecord& record = records_[index];
    if (!record.markerPlaced || record.marker) {
        return Result<void>::Success();
    }

    const Box2<float>& box = record.markerBounds;
    const Vec2 size = box.max - box.min;
    const Geometry area = GetGeometry().MakeChild(size, {1, 0, 0, 1, box.min.x, box.min.y}, {}, {});
    const LinearColor color = textStyle_.color.Resolve(list.Theme(), list.ColorContext());
    if (item.task) {
        // 체크 상자: 1 px 테두리, 체크면 체크 아이콘(읽기 전용 — GitHub처럼 표지를 숨긴다).
        PaintBox outline{area};
        outline.color = LinearColor{0, 0, 0, 0};
        outline.layer = layer;
        outline.roundedBox = true;
        outline.roundedSize = size;
        outline.outlineWidth = MarkdownOutlineWidth;
        outline.outlineColor = color;
        auto added = list.TryAddBox(outline);
        if (added && item.checked) {
            StyleBrush check =
                StyleBrush::SvgForeground(VectorImageKey::FromPath(MarkdownTaskCheckIcon), size);
            check.fill = textStyle_.color;
            added = list.TryAddBrush(area, check.Resolve(list.Theme(), list.ColorContext()),
                                     LinearColor{1, 1, 1, 1}, layer);
        }

        return added;
    }

    // 순서 없는 표지: 목록 깊이마다 채운 원 → 빈 원 → 채운 사각.
    usize level = 0;
    for (usize parent = blocks[item.parent].parent; parent != MarkdownDocument::NoParent;
         parent = blocks[parent].parent) {
        level += blocks[parent].kind == MarkdownBlockKind::List ? 1 : 0;
    }

    PaintBox shape{area};
    shape.color = color;
    shape.layer = layer;
    switch (level % MarkdownBulletShapes) {
    case 0:
        shape.roundedBox = true;
        shape.roundedSize = size;
        shape.cornerRadius = Vec4{size.x * 0.5f, size.x * 0.5f, size.x * 0.5f, size.x * 0.5f};
        break;
    case 1:
        shape.roundedBox = true;
        shape.roundedSize = size;
        shape.cornerRadius = Vec4{size.x * 0.5f, size.x * 0.5f, size.x * 0.5f, size.x * 0.5f};
        shape.color = LinearColor{0, 0, 0, 0};
        shape.outlineWidth = MarkdownOutlineWidth;
        shape.outlineColor = color;
        break;
    default:
        break;
    }

    return list.TryAddBox(shape);
}

Result<void> MarkdownView::OnPaint(PaintList& list, int32 layer) const noexcept {
    if (!document_) {
        return Result<void>::Success();
    }

    const Span<const MarkdownBlock> blocks = document_->Blocks();
    const LinearColor rule = style_.rule.Resolve(list.Theme(), list.ColorContext());
    const auto addBox = [&](const Box2<float>& box, LinearColor color) noexcept {
        const Vec2 size = box.max - box.min;
        return list.TryAddBox(
            {GetGeometry().MakeChild(size, {1, 0, 0, 1, box.min.x, box.min.y}, {}, {}), color,
             layer});
    };
    const auto addRounded = [&](const Box2<float>& box, const ColorRef& color,
                                const Vec4& radii) noexcept {
        const Vec2 size = box.max - box.min;
        PaintBox shape{GetGeometry().MakeChild(size, {1, 0, 0, 1, box.min.x, box.min.y}, {}, {})};
        shape.color = color.Resolve(list.Theme(), list.ColorContext());
        shape.layer = layer;
        if (radii != Vec4{}) {
            shape.roundedBox = true;
            shape.roundedSize = size;
            shape.cornerRadius = radii;
        }

        return list.TryAddBox(shape);
    };
    Result<void> painted = Result<void>::Success();
    for (usize i = 0; painted && i < blocks.Size(); ++i) {
        const MarkdownBlock& block = blocks[i];
        const BlockRecord& record = records_[i];
        if (!record.placed && block.kind != MarkdownBlockKind::ListItem) {
            continue;
        }

        const Box2<float>& box = record.bounds;
        switch (block.kind) {
        case MarkdownBlockKind::CodeBlock:
            painted = addRounded(
                box, style_.codeBackground,
                {style_.codeRadius, style_.codeRadius, style_.codeRadius, style_.codeRadius});
            break;
        case MarkdownBlockKind::Heading:
            if (block.level <= MarkdownRuledHeadingLevels) {
                painted = addBox(Box2<float>({box.min.x, box.max.y - style_.ruleThickness},
                                             {box.max.x, box.max.y}),
                                 rule);
            }

            break;
        case MarkdownBlockKind::ThematicBreak:
            painted = addBox(box, rule);
            break;
        case MarkdownBlockKind::Quote:
            painted = addBox(
                Box2<float>({box.min.x, box.min.y}, {box.min.x + style_.quoteBarWidth, box.max.y}),
                style_.quoteBar.Resolve(list.Theme(), list.ColorContext()));
            break;
        case MarkdownBlockKind::TableRow:
            if (style_.tableRows) {
                if (!block.header) {
                    // 줄들이 한 덩어리로 보이게 바깥 모서리만 둥글다.
                    const usize firstRow = block.parent + 1;
                    const usize firstBody =
                        blocks[firstRow].header ? records_[firstRow].subtreeEnd : firstRow;
                    const float top = i == firstBody ? style_.tableRowRadius : 0.0f;
                    const float bottom = record.subtreeEnd == records_[block.parent].subtreeEnd
                                             ? style_.tableRowRadius
                                             : 0.0f;
                    painted = addRounded(box, style_.tableRow, {top, top, bottom, bottom});
                }
            } else if (block.header) {
                painted =
                    addBox(box, style_.tableHeader.Resolve(list.Theme(), list.ColorContext()));
            }

            break;
        case MarkdownBlockKind::TableCell:
            if (style_.tableRows) {
                break;
            }

            // 셀마다 오른쪽·아래 선, 첫 열은 왼쪽, 머리 줄은 위 선도 긋는다.
            painted =
                addBox(Box2<float>({box.max.x - style_.ruleThickness, box.min.y}, box.max), rule);
            if (painted) {
                painted = addBox(
                    Box2<float>({box.min.x, box.max.y - style_.ruleThickness}, box.max), rule);
            }

            if (painted && block.column == 0) {
                painted = addBox(
                    Box2<float>(box.min, {box.min.x + style_.ruleThickness, box.max.y}), rule);
            }

            if (painted && block.header) {
                painted = addBox(
                    Box2<float>(box.min, {box.max.x, box.min.y + style_.ruleThickness}), rule);
            }

            break;
        case MarkdownBlockKind::ListItem:
            painted = PaintMarker(list, layer, i);
            break;
        default:
            break;
        }
    }

    return painted;
}

} // namespace rocks::ui
