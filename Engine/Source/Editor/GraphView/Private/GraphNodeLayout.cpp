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
        if (!ValidSize(row.labelSize) || !ValidSize(row.editorSize) || !ValidSize(row.innerSize)) {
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
    // 안쪽 핀은 열의 경계에 붙으므로 그쪽 여백이 핀 위젯과의 간격이 된다.
    return padding.left + style.pinWidgetInset * 2.0f + RowContent(style, row).x + padding.right +
           row.innerSize.x;
}

// 줄 내용이 바라는 높이다(최소 높이 전).
float NaturalSlotHeight(const GraphNodeStyle& style, const GraphMargin& padding,
                        const GraphPinRowInput& row) noexcept {
    return padding.top + style.pinWidgetInset * 2.0f + RowContent(style, row).y + padding.bottom;
}

// 줄 높이다(MEG4 — 최소 높이 pinRowMinHeight).
float SlotHeight(const GraphNodeStyle& style, const GraphMargin& padding,
                 const GraphPinRowInput& row) noexcept {
    return math::Max(style.pinRowMinHeight,
                     math::Max(NaturalSlotHeight(style, padding, row),
                               padding.top + row.innerSize.y + padding.bottom));
}

Box2<float> BoxAt(Vec2 origin, Vec2 size) noexcept {
    return Box2<float>(origin, {origin.x + size.x, origin.y + size.y});
}

// 핀을 더하는 단추의 상자 크기다(그림·간격·글자와 핀 위젯과 같은 안쪽 여백).
Vec2 AddPinBoxSize(const GraphNodeStyle& style, Vec2 label) noexcept {
    return {style.pinWidgetInset * 2.0f + style.addPinIconSize + style.pinLabelGap + label.x,
            style.pinWidgetInset * 2.0f + math::Max(style.addPinIconSize, label.y)};
}

float AddPinRowHeight(const GraphNodeStyle& style, Vec2 label) noexcept {
    return math::Max(style.pinRowMinHeight, AddPinBoxSize(style, label).y);
}

// 핀을 더하는 단추를 y에서 시작하는 줄에 놓는다. 그림은 핀 그림처럼 바깥쪽이다.
GraphAddPinLayout PlaceAddPin(const GraphNodeStyle& style, Vec2 label, bool input, float y,
                              float nodeWidth) noexcept {
    const Vec2 size = AddPinBoxSize(style, label);
    const Vec2 icon{style.addPinIconSize, style.addPinIconSize};
    const float left =
        input ? style.inputPinPadding.left : nodeWidth - style.outputPinPadding.right - size.x;
    const float middle = y + AddPinRowHeight(style, label) * 0.5f;
    const float start = left + style.pinWidgetInset;
    GraphAddPinLayout placed;
    placed.isShown = true;
    placed.box = BoxAt({left, middle - size.y * 0.5f}, size);
    placed.icon =
        BoxAt({input ? start : start + label.x + style.pinLabelGap, middle - icon.y * 0.5f}, icon);
    placed.label =
        BoxAt({input ? start + icon.x + style.pinLabelGap : start, middle - label.y * 0.5f}, label);
    return placed;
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

// 안쪽 핀을 열의 경계 split에 붙이고 줄 세로 가운데에 놓는다.
void PlaceInnerPins(Span<const GraphPinRowInput> rows, bool input, float split,
                    Array<GraphPinRowLayout>& out) noexcept {
    for (usize index = 0; index < rows.Size(); ++index) {
        const Vec2 size = rows[index].innerSize;
        const float left = input ? split - size.x : split;
        out[index].inner = BoxAt({left, out[index].slot.Center().y - size.y * 0.5f}, size);
    }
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

// 줄이 없는 핀이다. 상자는 노드 전체이고 끝점은 정한 한 점이다.
Result<void> PlaceWholePins(usize count, Vec2 size, Vec2 endpoint,
                            Array<GraphPinRowLayout>& out) noexcept {
    if (auto reserved = out.TryReserve(count); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < count; ++index) {
        GraphPinRowLayout placed;
        placed.widget = BoxAt({}, size);
        placed.slot = placed.widget;
        placed.icon = BoxAt(endpoint, {});
        placed.label = BoxAt(endpoint, {});
        placed.editor = BoxAt(endpoint, {});
        placed.inner = BoxAt(endpoint, {});
        placed.endpoint = endpoint;
        (void)out.TryPushBack(placed);
    }

    return Result<void>::Success();
}

// 본문이 없는 노드의 오류 줄이다. 상자 아래 가운데에 붙고 노드 크기에 들지 않는다.
void PlaceHangingError(Vec2 errorSize, GraphNodeLayout& out) noexcept {
    if (HasSize(errorSize)) {
        out.hasError = true;
        out.error = BoxAt({(out.size.x - errorSize.x) * 0.5f, out.size.y}, errorSize);
    }
}

Result<void> ComputeLinkLayout(const GraphNodeStyle& style, const GraphNodeLayoutInput& input,
                               GraphNodeLayout& out) noexcept {
    const Vec2 size = style.linkNodeSize;
    if (auto placed = PlaceWholePins(input.inputs.Size(), size, size * 0.5f, out.inputs); !placed) {
        return placed;
    }

    if (auto placed = PlaceWholePins(input.outputs.Size(), size, size * 0.5f, out.outputs);
        !placed) {
        return placed;
    }

    out.size = size;
    out.cornerRadius = math::Min(size.x, size.y) * 0.5f;
    out.title = BoxAt({}, {});
    out.titleText = BoxAt({}, {});
    out.titleDetails = BoxAt({}, {});
    out.pinArea = BoxAt({}, size);
    out.columnSplit = size.x;
    out.hasIcon = input.icon;
    out.icon = BoxAt({}, size);
    if (input.nestedIssue) {
        // 오른쪽 위다. 오른쪽 아래는 도메인의 작은 그림이 쓴다.
        out.hasNestedIssue = true;
        out.nestedIssue =
            BoxAt({size.x - style.linkBadgeSize, 0.0f}, {style.linkBadgeSize, style.linkBadgeSize});
    }

    PlaceHangingError(input.errorSize, out);
    return Result<void>::Success();
}

Result<void> ComputeBorderLayout(const GraphNodeStyle& style, const GraphNodeLayoutInput& input,
                                 GraphNodeLayout& out) noexcept {
    const float edge = style.borderNodeWidth;
    const GraphMargin& pad = style.borderNodePadding;
    const float iconRoom = input.icon ? style.nodeIconSize + style.pinLabelGap : 0.0f;
    const float issueRoom =
        input.nestedIssue ? style.titleButtonGap + style.nestedIssueIconSize : 0.0f;
    const Vec2 text{math::Max(input.titleSize.x, input.titleDetailsSize.x),
                    input.titleSize.y + input.titleDetailsSize.y};
    const float lineHeight = math::Max(text.y, input.icon ? style.nodeIconSize : 0.0f);
    const float titleHeight = pad.top + lineHeight + pad.bottom;
    const bool banner = HasSize(input.bannerSize);
    const bool error = HasSize(input.errorSize);
    float width =
        math::Max(style.borderNodeMinWidth, pad.left + iconRoom + text.x + issueRoom + pad.right);
    if (banner) {
        width = math::Max(width, input.bannerSize.x + style.bannerHorizontalPadding * 2.0f);
    }

    if (error) {
        width = math::Max(width, input.errorSize.x);
    }

    const float middle = edge + titleHeight * 0.5f;
    const float textLeft = edge + pad.left + iconRoom;
    const float textTop = middle - text.y * 0.5f;
    out.title = BoxAt({edge, edge}, {width, titleHeight});
    out.titleText = BoxAt({textLeft, textTop}, input.titleSize);
    out.titleDetails = BoxAt({textLeft, textTop + input.titleSize.y}, input.titleDetailsSize);
    out.hasIcon = input.icon;
    out.icon = BoxAt({edge + pad.left, middle - style.nodeIconSize * 0.5f},
                     {style.nodeIconSize, style.nodeIconSize});
    if (input.nestedIssue) {
        const float icon = style.nestedIssueIconSize;
        out.hasNestedIssue = true;
        out.nestedIssue =
            BoxAt({edge + width - pad.right - icon, middle - icon * 0.5f}, {icon, icon});
    }

    float y = edge + titleHeight;
    if (banner) {
        out.hasBanner = true;
        out.banner = BoxAt({edge + style.bannerHorizontalPadding, y},
                           {width - style.bannerHorizontalPadding * 2.0f, input.bannerSize.y});
        y += input.bannerSize.y;
    }

    if (error) {
        out.hasError = true;
        out.error = BoxAt({edge, y}, {width, input.errorSize.y});
        y += input.errorSize.y;
    }

    out.inside = Box2<float>({edge, edge}, {edge + width, y});
    out.size = {width + edge * 2.0f, y + edge};
    // 띠와 오류 줄이 붙어도 모서리는 그대로다.
    out.cornerRadius = math::Min(input.cornerRadius, titleHeight * 0.5f + edge);
    out.pinArea = out.inside;
    out.columnSplit = out.size.x;
    const float center = out.size.y * 0.5f;
    if (auto placed = PlaceWholePins(input.inputs.Size(), out.size, {0.0f, center}, out.inputs);
        !placed) {
        return placed;
    }

    return PlaceWholePins(input.outputs.Size(), out.size, {out.size.x, center}, out.outputs);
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
    PlaceHangingError(input.errorSize, out);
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
    out.hasMenuButton = false;
    out.hasNestedIssue = false;
    out.addInput = {};
    out.addOutput = {};
    out.hasBody = false;
    out.hasLive = false;
    out.cornerRadius = style.bodyCornerRadius;
    out.inside = {};
    out.hasIcon = false;
    if (!ValidSize(input.titleSize) || !ValidSize(input.titleDetailsSize) ||
        !ValidSize(input.bannerSize) || !ValidSize(input.errorSize) || !ValidSize(input.bodySize) ||
        !ValidSize(input.liveSize) || !ValidSize(input.addInputSize) ||
        !ValidSize(input.addOutputSize) || !ValidSize({input.cornerRadius, 0.0f}) ||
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

    if (input.form == GraphNodeForm::Border) {
        return ComputeBorderLayout(style, input, out);
    }

    if (input.form == GraphNodeForm::Link) {
        return ComputeLinkLayout(style, input, out);
    }

    const GraphMargin& title = style.titlePadding;
    // 설명 줄이 있어도 핀이 격자에 맞게, 그 높이는 격자 간격의 배수로 올린다(UE
    // SGraphNode::GetTitleBottomHeight의 여러 줄 제목과 같다).
    const float detailsHeight =
        math::Ceil(input.titleDetailsSize.y / GraphSnapGridSize) * GraphSnapGridSize;
    const float titleHeight = title.top + input.titleSize.y + detailsHeight + title.bottom;
    const float titleWidth = math::Max(input.titleSize.x, input.titleDetailsSize.x);
    float width = title.left + titleWidth + title.right;
    const bool hasEye = input.bodyArrow && input.previewButton;
    const uint32 buttonCount = (input.bodyArrow ? 1u : 0u) + (hasEye ? 1u : 0u) +
                               (input.menuButton ? 1u : 0u) + (input.nestedIssue ? 1u : 0u);
    if (buttonCount > 0) {
        width = title.left + titleWidth + style.titleButtonGap +
                style.titleButtonSize * static_cast<float>(buttonCount) + style.titleButtonMargin;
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

    const bool addsInput = HasSize(input.addInputSize);
    const bool addsOutput = HasSize(input.addOutputSize);
    const float inputRowsHeight = inputHeight;
    const float outputRowsHeight = outputHeight;
    if (addsInput) {
        inputWidth = math::Max(inputWidth, style.inputPinPadding.left +
                                               AddPinBoxSize(style, input.addInputSize).x +
                                               style.inputPinPadding.right);
        inputHeight += AddPinRowHeight(style, input.addInputSize);
    }

    if (addsOutput) {
        outputWidth = math::Max(outputWidth, style.outputPinPadding.left +
                                                 AddPinBoxSize(style, input.addOutputSize).x +
                                                 style.outputPinPadding.right);
        outputHeight += AddPinRowHeight(style, input.addOutputSize);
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
    const bool live = HasSize(input.liveSize);
    const bool banner = HasSize(input.bannerSize);
    const bool error = HasSize(input.errorSize);
    if (live) {
        width = math::Max(width, input.liveSize.x);
    }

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
    // 오른쪽 끝부터 화살표, 눈, 메뉴다.
    float buttonRight = width - style.titleButtonMargin;
    const auto placeButton = [&](bool shows, bool& has, Box2<float>& box) noexcept {
        has = shows;
        if (shows) {
            buttonRight -= style.titleButtonSize;
            box = BoxAt({buttonRight, (titleHeight - style.titleButtonSize) * 0.5f},
                        {style.titleButtonSize, style.titleButtonSize});
        }
    };
    placeButton(input.bodyArrow, out.hasBodyArrow, out.bodyArrow);
    placeButton(hasEye, out.hasPreviewButton, out.previewButton);
    placeButton(input.menuButton, out.hasMenuButton, out.menuButton);
    placeButton(input.nestedIssue, out.hasNestedIssue, out.nestedIssue);
    if (out.hasNestedIssue) {
        const float icon = math::Min(style.nestedIssueIconSize, style.titleButtonSize);
        out.nestedIssue =
            BoxAt(out.nestedIssue.Center() - Vec2{icon, icon} * 0.5f, Vec2{icon, icon});
    }

    const float pinTop = titleHeight + style.pinAreaVerticalPadding;
    if (auto placed = PlaceColumn(style, input.inputs, true, pinTop, width, out.inputs); !placed) {
        return placed;
    }

    if (auto placed = PlaceColumn(style, input.outputs, false, pinTop, width, out.outputs);
        !placed) {
        return placed;
    }

    if (addsInput) {
        out.addInput =
            PlaceAddPin(style, input.addInputSize, true, pinTop + inputRowsHeight, width);
    }

    if (addsOutput) {
        out.addOutput =
            PlaceAddPin(style, input.addOutputSize, false, pinTop + outputRowsHeight, width);
    }

    float y = pinTop + math::Max(inputHeight, outputHeight) + style.pinAreaVerticalPadding;
    out.pinArea = Box2<float>({0.0f, titleHeight}, {width, y});
    const bool leftBody = body && side == GraphNodeBodySide::Left;
    if (input.outputs.IsEmpty() && !addsOutput) {
        out.columnSplit = width;
    } else if (input.inputs.IsEmpty() && !addsInput && !leftBody) {
        out.columnSplit = 0.0f;
    } else {
        out.columnSplit = width - outputWidth;
    }

    PlaceInnerPins(input.inputs, true, out.columnSplit, out.inputs);
    PlaceInnerPins(input.outputs, false, out.columnSplit, out.outputs);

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

    if (live) {
        out.hasLive = true;
        out.live = BoxAt({0.0f, y}, {width, input.liveSize.y});
        y += input.liveSize.y;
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
