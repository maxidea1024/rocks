#include "GraphGestureRules.h"

#include <Core/Math/MathUtility.h>
#include <GraphView/GraphNodeBodySide.h>
#include <GraphView/GraphNodeLayout.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks::editor {

namespace {

bool ValidSize(Vec2 size) noexcept {
    return math::IsFinite(size.x) && math::IsFinite(size.y) && size.x >= 0.0f && size.y >= 0.0f;
}

bool ValidRows(Span<const GraphPinRowInput> rows) noexcept {
    for (const GraphPinRowInput& row : rows) {
        if (!ValidSize(row.labelSize) || !ValidSize(row.editorSize)) {
            return false;
        }
    }

    return true;
}

bool HasSize(Vec2 size) noexcept {
    return size.x > 0.0f || size.y > 0.0f;
}

Vec2 IconSize(const GraphNodeStyle& style, nodegraph::PinKind kind) noexcept {
    return kind == nodegraph::PinKind::Flow ? style.flowPinIconSize : style.dataPinIconSize;
}

// 편집기를 이름 아래 줄로 내리는지다(11.4.7절 GD-V53 — UE SGraphPin SWrapBox: 이름 + 간격 +
// 편집기가 원하는 폭을 넘으면).
bool RowWraps(const GraphNodeStyle& style, const GraphPinRowInput& row) noexcept {
    return row.editorSize.x > 0.0f &&
           row.labelSize.x + style.pinLabelGap + row.editorSize.x > style.pinValueWrapWidth;
}

// 첫 줄(그림·이름) 높이다.
float FirstLineHeight(const GraphNodeStyle& style, const GraphPinRowInput& row) noexcept {
    return math::Max(IconSize(style, row.kind).y, row.labelSize.y);
}

// 핀 위젯 안 내용(그림·간격·이름·편집기)의 폭과 높이다.
Vec2 RowContent(const GraphNodeStyle& style, const GraphPinRowInput& row) noexcept {
    const Vec2 icon = IconSize(style, row.kind);
    if (RowWraps(style, row)) {
        const float width =
            icon.x + style.pinLabelGap + math::Max(row.labelSize.x, row.editorSize.x);
        return {width, FirstLineHeight(style, row) + style.pinValueWrapGap + row.editorSize.y};
    }

    float width = icon.x + style.pinLabelGap + row.labelSize.x;
    if (row.editorSize.x > 0.0f) {
        width += style.pinLabelGap + row.editorSize.x;
    }

    const float height = math::Max(icon.y, math::Max(row.labelSize.y, row.editorSize.y));
    return {width, height};
}

float SlotWidth(const GraphNodeStyle& style, const GraphMargin& padding,
                const GraphPinRowInput& row) noexcept {
    return padding.left + style.pinWidgetInset * 2.0f + RowContent(style, row).x + padding.right;
}

// 줄 내용이 바라는 높이다(최소 높이 전).
float NaturalSlotHeight(const GraphNodeStyle& style, const GraphMargin& padding,
                        const GraphPinRowInput& row) noexcept {
    return padding.top + style.pinWidgetInset * 2.0f + RowContent(style, row).y + padding.bottom;
}

// 줄 높이다(MEG4 — 최소 높이 pinRowMinHeight).
float SlotHeight(const GraphNodeStyle& style, const GraphMargin& padding,
                 const GraphPinRowInput& row) noexcept {
    return math::Max(style.pinRowMinHeight, NaturalSlotHeight(style, padding, row));
}

Box2<float> BoxAt(Vec2 origin, Vec2 size) noexcept {
    return Box2<float>(origin, {origin.x + size.x, origin.y + size.y});
}

// 한쪽 열의 줄을 위에서부터 놓는다. input이면 왼쪽 가장자리 기준, 아니면 nodeWidth 오른쪽 기준이다.
Result<void> PlaceColumn(const GraphNodeStyle& style, Span<const GraphPinRowInput> rows, bool input,
                         float top, float nodeWidth, Array<GraphPinRowLayout>& out) noexcept {
    const GraphMargin& padding = input ? style.inputPinPadding : style.outputPinPadding;
    if (auto reserved = out.TryReserve(rows.Size()); !reserved) {
        return reserved;
    }

    float y = top;
    for (const GraphPinRowInput& row : rows) {
        const Vec2 content = RowContent(style, row);
        const Vec2 icon = IconSize(style, row.kind);
        const float slotHeight = SlotHeight(style, padding, row);
        // 최소 높이로 늘어난 줄은 위젯을 세로 가운데에 둔다.
        const float extra = slotHeight - NaturalSlotHeight(style, padding, row);
        const float widgetWidth = style.pinWidgetInset * 2.0f + content.x;
        const float widgetHeight = style.pinWidgetInset * 2.0f + content.y;
        const float widgetLeft = input ? padding.left : nodeWidth - padding.right - widgetWidth;
        const float widgetTop = y + padding.top + extra * 0.5f;
        const float contentLeft = widgetLeft + style.pinWidgetInset;
        const float contentRight = widgetLeft + widgetWidth - style.pinWidgetInset;
        const bool wraps = RowWraps(style, row);
        // 내린 줄이면 그림·이름·끝점은 첫 줄 가운데다(UE는 줄 전체 가운데 — 선이 이름 줄에 닿는
        // 편이 읽기 쉬워 바꾼다, GD-V53 구현).
        const float middle =
            wraps ? widgetTop + style.pinWidgetInset + FirstLineHeight(style, row) * 0.5f
                  : widgetTop + widgetHeight * 0.5f;

        GraphPinRowLayout placed;
        placed.slot =
            Box2<float>({input ? 0.0f : nodeWidth - SlotWidth(style, padding, row), y},
                        {input ? SlotWidth(style, padding, row) : nodeWidth, y + slotHeight});
        placed.widget = BoxAt({widgetLeft, widgetTop}, {widgetWidth, widgetHeight});
        placed.wrapped = wraps;
        if (wraps) {
            const float editorTop = widgetTop + style.pinWidgetInset + FirstLineHeight(style, row) +
                                    style.pinValueWrapGap;
            if (input) {
                placed.icon = BoxAt({contentLeft, middle - icon.y * 0.5f}, icon);
                const float labelLeft = contentLeft + icon.x + style.pinLabelGap;
                placed.label = BoxAt({labelLeft, middle - row.labelSize.y * 0.5f}, row.labelSize);
                placed.editor = BoxAt({labelLeft, editorTop}, row.editorSize);
                placed.endpoint = {contentLeft, middle};
            } else {
                placed.icon = BoxAt({contentRight - icon.x, middle - icon.y * 0.5f}, icon);
                const float labelRight = contentRight - icon.x - style.pinLabelGap;
                placed.label = BoxAt(
                    {labelRight - row.labelSize.x, middle - row.labelSize.y * 0.5f}, row.labelSize);
                placed.editor = BoxAt({labelRight - row.editorSize.x, editorTop}, row.editorSize);
                placed.endpoint = {contentRight, middle};
            }
        } else if (input) {
            // 그림 → 간격 → 이름 → 간격 → 편집기.
            placed.icon = BoxAt({contentLeft, middle - icon.y * 0.5f}, icon);
            const float labelLeft = contentLeft + icon.x + style.pinLabelGap;
            placed.label = BoxAt({labelLeft, middle - row.labelSize.y * 0.5f}, row.labelSize);
            placed.editor = BoxAt(
                {labelLeft + row.labelSize.x + style.pinLabelGap, middle - row.editorSize.y * 0.5f},
                row.editorSize);
            placed.endpoint = {contentLeft, middle};
        } else {
            // 편집기 → 이름 → 간격 → 그림(오른쪽 끝).
            placed.icon = BoxAt({contentRight - icon.x, middle - icon.y * 0.5f}, icon);
            const float labelRight = contentRight - icon.x - style.pinLabelGap;
            placed.label = BoxAt({labelRight - row.labelSize.x, middle - row.labelSize.y * 0.5f},
                                 row.labelSize);
            placed.editor =
                BoxAt({labelRight - row.labelSize.x - style.pinLabelGap - row.editorSize.x,
                       middle - row.editorSize.y * 0.5f},
                      row.editorSize);
            placed.endpoint = {contentRight, middle};
        }

        (void)out.TryPushBack(placed);
        y += slotHeight;
    }

    return Result<void>::Success();
}

// 재경유 점의 핀 줄을 가운데에 모은다(GD-V121).
Result<void> PlaceReroutePins(const GraphNodeStyle& style, Span<const GraphPinRowInput> rows,
                              Array<GraphPinRowLayout>& out) noexcept {
    if (auto reserved = out.TryReserve(rows.Size()); !reserved) {
        return reserved;
    }

    const Vec2 center = style.rerouteSize * 0.5f;
    for (const GraphPinRowInput& row : rows) {
        const Vec2 icon = IconSize(style, row.kind);
        const Vec2 widget{icon.x + style.pinWidgetInset * 2.0f,
                          icon.y + style.pinWidgetInset * 2.0f};
        GraphPinRowLayout placed;
        placed.widget = BoxAt(center - widget * 0.5f, widget);
        placed.slot = placed.widget;
        placed.icon = BoxAt(center - icon * 0.5f, icon);
        placed.label = BoxAt(center, {});
        placed.editor = BoxAt(center, {});
        placed.endpoint = center;
        (void)out.TryPushBack(placed);
    }

    return Result<void>::Success();
}

Result<void> ComputeRerouteLayout(const GraphNodeStyle& style, const GraphNodeLayoutInput& input,
                                  GraphNodeLayout& out) noexcept {
    if (auto placed = PlaceReroutePins(style, input.inputs, out.inputs); !placed) {
        return placed;
    }

    if (auto placed = PlaceReroutePins(style, input.outputs, out.outputs); !placed) {
        return placed;
    }

    const Vec2 size = style.rerouteSize;
    out.size = size;
    out.title = BoxAt({}, {});
    out.titleText = BoxAt({}, {});
    out.titleDetails = BoxAt({}, {});
    out.pinArea = BoxAt({}, size);
    out.columnSplit = size.x;
    if (HasSize(input.errorSize)) {
        out.hasError = true;
        out.error = BoxAt({(size.x - input.errorSize.x) * 0.5f, size.y}, input.errorSize);
    }

    return Result<void>::Success();
}

} // namespace

Result<void> ComputeGraphNodeLayout(const GraphNodeStyle& style, const GraphNodeLayoutInput& input,
                                    GraphNodeLayout& out) noexcept {
    out.inputs.Clear();
    out.outputs.Clear();
    out.hasBanner = false;
    out.hasError = false;
    out.hasAdvancedArrow = false;
    out.hasBodyArrow = false;
    out.hasPreviewButton = false;
    out.hasBody = false;
    if (!ValidSize(input.titleSize) || !ValidSize(input.titleDetailsSize) ||
        !ValidSize(input.bannerSize) || !ValidSize(input.errorSize) || !ValidSize(input.bodySize) ||
        !ValidRows(input.inputs) || !ValidRows(input.outputs)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (input.inputs.Size() > nodegraph::MaxPinsPerNode ||
        input.outputs.Size() > nodegraph::MaxPinsPerNode) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (input.reroute) {
        return ComputeRerouteLayout(style, input, out);
    }

    const GraphMargin& title = style.titlePadding;
    // 설명 줄이 있어도 핀이 격자에 맞게, 그 높이는 격자 간격의 배수로 올린다(UE
    // SGraphNode::GetTitleBottomHeight의 여러 줄 제목과 같다).
    const float detailsHeight =
        math::Ceil(input.titleDetailsSize.y / GraphSnapGridSize) * GraphSnapGridSize;
    const float titleHeight = title.top + input.titleSize.y + detailsHeight + title.bottom;
    const float titleWidth = math::Max(input.titleSize.x, input.titleDetailsSize.x);
    float width = title.left + titleWidth + title.right;
    if (input.bodyArrow) {
        const float buttons =
            input.previewButton ? style.titleButtonSize * 2.0f : style.titleButtonSize;
        width = title.left + titleWidth + style.titleButtonGap + buttons + style.titleButtonMargin;
    }

    // 열 폭과 높이다.
    float inputWidth = 0.0f;
    float inputHeight = 0.0f;
    for (const GraphPinRowInput& row : input.inputs) {
        inputWidth = math::Max(inputWidth, SlotWidth(style, style.inputPinPadding, row));
        inputHeight += SlotHeight(style, style.inputPinPadding, row);
    }

    float outputWidth = 0.0f;
    float outputHeight = 0.0f;
    for (const GraphPinRowInput& row : input.outputs) {
        outputWidth = math::Max(outputWidth, SlotWidth(style, style.outputPinPadding, row));
        outputHeight += SlotHeight(style, style.outputPinPadding, row);
    }

    const float inputPinsHeight = inputHeight;
    const float outputPinsHeight = outputHeight;
    const bool body = HasSize(input.bodySize);
    const GraphNodeBodySide side =
        ChooseGraphNodeBodySide(input.inputs.Size(), input.outputs.Size());
    if (body && side == GraphNodeBodySide::Left) {
        inputWidth = math::Max(inputWidth, input.bodySize.x);
        inputHeight += input.bodySize.y;
    } else if (body && side == GraphNodeBodySide::Right) {
        outputWidth = math::Max(outputWidth, input.bodySize.x);
        outputHeight += input.bodySize.y;
    } else if (body) {
        width = math::Max(width, input.bodySize.x);
    }

    width = math::Max(width, math::Max(style.minNodeWidth, inputWidth + outputWidth));
    const bool banner = HasSize(input.bannerSize);
    const bool error = HasSize(input.errorSize);
    if (banner) {
        width = math::Max(width, input.bannerSize.x + style.bannerHorizontalPadding * 2.0f);
    }

    if (error) {
        width = math::Max(width, input.errorSize.x);
    }

    const GraphMargin& arrow = style.advancedArrowPadding;
    if (input.advancedArrow) {
        width = math::Max(width, arrow.left + style.advancedArrowHeight + arrow.right);
    }

    out.title = BoxAt({0.0f, 0.0f}, {width, titleHeight});
    out.titleText = BoxAt({title.left, title.top}, input.titleSize);
    out.titleDetails = BoxAt({title.left, title.top + input.titleSize.y}, input.titleDetailsSize);
    if (input.bodyArrow) {
        out.hasBodyArrow = true;
        out.bodyArrow = BoxAt({width - style.titleButtonMargin - style.titleButtonSize,
                               (titleHeight - style.titleButtonSize) * 0.5f},
                              {style.titleButtonSize, style.titleButtonSize});
        if (input.previewButton) {
            out.hasPreviewButton = true;
            out.previewButton = BoxAt(out.bodyArrow.min - Vec2{style.titleButtonSize, 0.0f},
                                      {style.titleButtonSize, style.titleButtonSize});
        }
    }

    const float pinTop = titleHeight + style.pinAreaVerticalPadding;
    if (auto placed = PlaceColumn(style, input.inputs, true, pinTop, width, out.inputs); !placed) {
        return placed;
    }

    if (auto placed = PlaceColumn(style, input.outputs, false, pinTop, width, out.outputs);
        !placed) {
        return placed;
    }

    float y = pinTop + math::Max(inputHeight, outputHeight) + style.pinAreaVerticalPadding;
    out.pinArea = Box2<float>({0.0f, titleHeight}, {width, y});
    const bool leftBody = body && side == GraphNodeBodySide::Left;
    if (input.outputs.IsEmpty()) {
        out.columnSplit = width;
    } else if (input.inputs.IsEmpty() && !leftBody) {
        out.columnSplit = 0.0f;
    } else {
        out.columnSplit = width - outputWidth;
    }

    if (body) {
        out.hasBody = true;
        if (side == GraphNodeBodySide::Left) {
            out.body = BoxAt({0.0f, pinTop + inputPinsHeight}, input.bodySize);
        } else if (side == GraphNodeBodySide::Right) {
            out.body = BoxAt({width - input.bodySize.x, pinTop + outputPinsHeight}, input.bodySize);
        } else {
            out.body = BoxAt({(width - input.bodySize.x) * 0.5f, y}, input.bodySize);
            y += input.bodySize.y;
        }
    }

    if (banner) {
        out.hasBanner = true;
        out.banner = BoxAt({style.bannerHorizontalPadding, y},
                           {width - style.bannerHorizontalPadding * 2.0f, input.bannerSize.y});
        y += input.bannerSize.y;
    }

    if (error) {
        out.hasError = true;
        out.error = BoxAt({0.0f, y}, {width, input.errorSize.y});
        y += input.errorSize.y;
    }

    if (input.advancedArrow) {
        out.hasAdvancedArrow = true;
        out.advancedArrow = BoxAt({arrow.left, y + arrow.top},
                                  {width - arrow.left - arrow.right, style.advancedArrowHeight});
        y += arrow.top + style.advancedArrowHeight + arrow.bottom;
    }

    out.size = {width, y};
    return Result<void>::Success();
}

} // namespace rocks::editor
