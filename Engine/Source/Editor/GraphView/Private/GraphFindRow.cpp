#include "GraphFindRow.h"

#include "GraphFindTree.h"
#include "GraphViewIcons.h"
#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Lists/ExpanderArrow.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 줄 높이와 부품 사이 간격이다(논리 px — 노드 메뉴·팔레트와 같다).
constexpr float GraphFindRowHeight = 20.0f;
constexpr float GraphFindRowGap = 4.0f;
// 아이콘 칸의 폭이다. 핀 그림은 작으므로 칸 가운데에 둔다(이름이 나란하다).
constexpr float GraphFindIconColumn = 16.0f;
constexpr Vec2 GraphFindItemIconSize{16.0f, 16.0f};
constexpr Vec2 GraphFindDataPinIconSize{11.0f, 11.0f};
constexpr Vec2 GraphFindFlowPinIconSize{9.0f, 12.0f};
// 오른쪽 글이 받을 수 있는 폭의 몫이다(이름과 반씩).
constexpr float GraphFindDetailShare = 0.5f;

constexpr TextLiteral GraphFindInsideName =
    Loc("GraphView.Find.Inside", "Is found inside of {Name}",
        {.note = "A find result whose match is in the graph that the node refers to."});
constexpr TextLiteral GraphFindNamedNode =
    Loc("GraphView.Find.NamedNode", "{Name} - {Type}",
        {.note = "A find result: the node's title, then the name of its type."});
constexpr TextLiteral GraphFindPinValue = Loc("GraphView.Find.PinValue", "({Value})");
constexpr TextLiteral GraphFindNodeComment =
    Loc("GraphView.Find.NodeComment", "Node Comment:[{Comment}]");
constexpr TextLiteral GraphFindToolTip =
    Loc("GraphView.Find.ToolTip", "{Category} : {Name}",
        {.note = "The tooltip of a find result: Node, Pin or Comment, then its name."});
constexpr TextLiteral GraphFindToolTipDetail =
    Loc("GraphView.Find.ToolTipDetail", "{Line}\n{Detail}",
        {.note = "The tooltip of a find result with a pin value or a node comment below."});
constexpr TextLiteral GraphFindNodeCategory = Loc("GraphView.Find.Category.Node", "Node");
constexpr TextLiteral GraphFindPinCategory = Loc("GraphView.Find.Category.Pin", "Pin");
constexpr TextLiteral GraphFindCommentCategory = Loc("GraphView.Find.Category.Comment", "Comment");

Text GraphFindItemName(const GraphFindItem& item) noexcept {
    Text name = item.typeName.IsEmpty() ? item.title.Clone()
                                        : Text::Format(Text(GraphFindNamedNode),
                                                       {{"Name", ui::BlankIfEmpty(item.title)},
                                                        {"Type", item.typeName.Clone()}});
    return item.inside ? Text::Format(Text(GraphFindInsideName), {{"Name", ui::BlankIfEmpty(name)}})
                       : Move(name);
}

Result<void> PlaceGraphFindCell(ui::Element& child, const ui::Geometry& row, float x,
                                Vec2 size) noexcept {
    return child.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

} // namespace

GraphFindRow::GraphFindRow(Allocator& allocator, GraphFindTree& tree) noexcept
    : Element(allocator), allocator_(allocator), tree_(tree) {
}

GraphFindRow::~GraphFindRow() noexcept = default;

Result<void> GraphFindRow::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto expander = SharedPtr<ui::ExpanderArrow>::TryMake(allocator_, allocator_);
    auto name = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto detail = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!expander || !name || !detail) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = ui::EnableEllipsis(*name.Value(), allocator_, tree_.Shaper(), ui::NormalFontSize);
    if (ready) {
        ready = ui::EnableEllipsis(*detail.Value(), allocator_, tree_.Shaper(), ui::NormalFontSize);
    }

    if (ready) {
        ready = TryAddChild(expander.Value());
    }

    if (ready) {
        ready = TryAddChild(name.Value());
    }

    if (ready) {
        ready = TryAddChild(detail.Value());
    }

    if (!ready) {
        return ready;
    }

    expander_ = expander.Value();
    name_ = name.Value();
    detail_ = detail.Value();
    // 툴팁은 행이 단다.
    name_->SetVisibility(ui::Visibility::HitTestInvisible);
    detail_->SetVisibility(ui::Visibility::Collapsed);
    initialized_ = true;
    return Result<void>::Success();
}

Result<void> GraphFindRow::Bind(ui::TableItem item) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    expander_->Bind(item);
    auto bound = BindEntry(item.key);
    if (!bound) {
        Log::Warning(LogGraphView, "A graph find row {Key} could not be bound ({Error})", item.key,
                     ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
    return bound;
}

Result<void> GraphFindRow::BindEntry(uint64 key) noexcept {
    const GraphFindTree::Entry entry = tree_.EntryOfKey(key);
    if (entry.item == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Text name;
    Text detail;
    Text category;
    if (entry.pin != nullptr) {
        const bool flow = entry.pin->kind == nodegraph::PinKind::Flow;
        iconSize_ = flow ? GraphFindFlowPinIconSize : GraphFindDataPinIconSize;
        icon_ = ui::StyleBrush::SvgForeground(flow ? graph_icons::PinFlow : graph_icons::PinData,
                                              iconSize_);
        icon_.fill = ui::ColorRef::Specified(entry.pin->color);
        name = ui::BlankIfEmpty(entry.pin->name);
        category = Text(GraphFindPinCategory);
        if (!entry.pin->value.IsEmpty()) {
            detail = Text::Format(Text(GraphFindPinValue), {{"Value", entry.pin->value}});
        }

        detail_->SetColor(ui::ColorRef{.source = ui::ColorSource::Foreground});
    } else {
        const bool comment = entry.item->kind == GraphFindItemKind::Comment;
        iconSize_ = GraphFindItemIconSize;
        icon_ = ui::StyleBrush::SvgForeground(
            comment ? graph_icons::FindComment : graph_icons::FindNode, iconSize_);
        name = ui::BlankIfEmpty(GraphFindItemName(*entry.item));
        category = comment ? Text(GraphFindCommentCategory) : Text(GraphFindNodeCategory);
        if (!entry.item->bubble.IsEmpty()) {
            detail = Text::Format(Text(GraphFindNodeComment), {{"Comment", entry.item->bubble}});
        }

        detail_->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::AccentYellow));
    }

    if (auto bound = BindHighlighted(*name_, name); !bound) {
        return bound;
    }

    detail_->SetVisibility(detail.IsEmpty() ? ui::Visibility::Collapsed
                                            : ui::Visibility::HitTestInvisible);
    if (!detail.IsEmpty()) {
        if (auto bound = BindHighlighted(*detail_, detail); !bound) {
            return bound;
        }
    }

    Text toolTip = Text::Format(Text(GraphFindToolTip), {{"Category", category}, {"Name", name}});
    if (!detail.IsEmpty()) {
        toolTip =
            Text::Format(Text(GraphFindToolTipDetail), {{"Line", toolTip}, {"Detail", detail}});
    }

    return ui::SetTextToolTip(*this, allocator_, tree_.Shaper(), toolTip);
}

Result<void> GraphFindRow::BindHighlighted(ui::TextLabel& label, const Text& text) noexcept {
    auto bound = label.BindText(ui::BlankIfEmpty(text), tree_.Shaper(),
                                ui::FontStyle{.size = ui::NormalFontSize});
    if (!bound) {
        return bound;
    }

    Array<ui::TextByteRange> ranges(allocator_);
    if (auto found = tree_.Terms().Highlights(label.GetText(), ranges); !found) {
        return found;
    }

    return label.SetHighlightRanges(ranges.View(),
                                    ui::ColorRef::FromTheme(ui::ThemeSlot::Highlight));
}

Vec2 GraphFindRow::ComputeDesiredSize(float) const noexcept {
    return {0, GraphFindRowHeight};
}

Result<void> GraphFindRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    const Vec2 expanderSize = expander_->ComputeDesiredSize(1);
    if (auto placed = PlaceGraphFindCell(*expander_, geometry, GraphFindRowGap, expanderSize);
        !placed) {
        return placed;
    }

    const float iconLeft = GraphFindRowGap + expanderSize.x + GraphFindRowGap;
    iconAt_ = {iconLeft + (GraphFindIconColumn - iconSize_.x) * 0.5f,
               (geometry.size.y - iconSize_.y) * 0.5f};
    const float left = iconLeft + GraphFindIconColumn + GraphFindRowGap;
    float right = math::Max(left, geometry.size.x - GraphFindRowGap);
    const Vec2 nameSize = name_->GetDesiredSize();
    if (detail_->GetVisibility() != ui::Visibility::Collapsed) {
        // 이름이 짧으면 남는 폭을 모두 쓴다.
        const Vec2 size = detail_->GetDesiredSize();
        const float room = right - left;
        const float width = math::Min(
            size.x, math::Max(room * GraphFindDetailShare, room - nameSize.x - GraphFindRowGap));
        if (auto placed = PlaceGraphFindCell(*detail_, geometry, right - width, {width, size.y});
            !placed) {
            return placed;
        }

        right = math::Max(left, right - width - GraphFindRowGap);
    }

    return PlaceGraphFindCell(*name_, geometry, left, {right - left, nameSize.y});
}

Result<void> GraphFindRow::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    if (iconSize_.x <= 0.0f) {
        return Result<void>::Success();
    }

    return list.TryAddBrush(
        GetGeometry().MakeChild(iconSize_, {1, 0, 0, 1, iconAt_.x, iconAt_.y}, {}, {}),
        icon_.Resolve(list.Theme(), list.ColorContext()), LinearColor{1, 1, 1, 1}, layer);
}

} // namespace rocks::editor
