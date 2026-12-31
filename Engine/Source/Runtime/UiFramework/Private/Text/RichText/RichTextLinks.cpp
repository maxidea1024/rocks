// RichText의 링크 부분이다(Docs/Design/UiToolkit 27.7절): 링크 값·판정·hover·누름·열기·툴팁·초점
// 외곽선. 본체(마크업·셰이핑·객체 배치)는 RichText.cpp다.
#include <UiFramework/Text/RichText/RichText.h>

#include <Core/Diagnostics/Log.h>
#include <UiCore/InputMetrics.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/PlainLabel.h>

#include "RichTextLinkTarget.h"

namespace rocks::ui {

namespace {

constexpr LogCategory LogRichTextLink{"UiFramework.RichText"};
// 같은 줄의 두 조각을 한 상자로 이을 때 허용하는 x 틈(px)이다(말줄임 Middle의 두 구간은 잇지
// 않는다).
constexpr float LinkPieceGapTolerance = 0.5f;

// 창 좌표를 요소 로컬로 바꾼다.
bool RichTextToLocal(const Geometry& geometry, Vec2 window, Vec2& local) noexcept {
    AffineTransform2D inverse;
    if (!geometry.render.TryInverse(inverse)) {
        return false;
    }

    local = inverse.Apply(window);
    return local.IsFinite();
}

// 같은 줄에서 이어지는 상자인지다.
bool ContinuesPiece(const Box2<float>& piece, const Box2<float>& next) noexcept {
    return next.min.y == piece.min.y &&
           math::Abs(next.min.x - piece.max.x) <= LinkPieceGapTolerance;
}

} // namespace

template <typename Visit>
void RichText::ForEachVisibleCluster(Visit&& visit) const noexcept {
    if (!label_) {
        return;
    }

    const auto lines = label_->Layout().Lines();
    const auto visual = label_->Layout().VisualClusters();
    const auto one = [&](usize row, usize index, float shift) noexcept -> bool {
        const text::TextLine& line = lines[row];
        const text::VisualCluster& cluster = visual[line.firstVisual + index];
        // 아직 드러나지 않은 글자는 건너뛴다(53.9.4절).
        if (!label_->IsClusterRevealed(cluster.logicalIndex)) {
            return true;
        }

        const float x = cluster.x + shift;
        return visit(cluster.logicalIndex,
                     Box2<float>({x, line.y}, {x + cluster.advance, line.y + line.height}));
    };
    // 말줄임 중이면 그리는 구간만(그 이동량을 더해) 본다(27.9절).
    if (label_->IsElided()) {
        for (const LabelVisibleRun& run : label_->VisibleRuns()) {
            for (usize v = run.first; v < run.first + run.count; ++v) {
                if (!one(run.line, v, run.shift)) {
                    return;
                }
            }
        }

        return;
    }

    for (usize row = 0; row < lines.Size(); ++row) {
        for (usize v = 0; v < lines[row].visualCount; ++v) {
            if (!one(row, v, 0)) {
                return;
            }
        }
    }
}

Result<void> RichText::AddLink(const RichTextTagView& tag, Array<LinkRecord>& links) noexcept {
    LinkRecord record(allocator_);
    for (usize i = 0; i < tag.AttributeCount(); ++i) {
        const StringView name = tag.AttributeName(i);
        const StringView value = tag.AttributeValue(i);
        RichTextLink::Field field;
        field.nameOffset = record.data.View().ByteCount();
        field.nameLength = name.ByteCount();
        field.valueOffset = field.nameOffset + name.ByteCount();
        field.valueLength = value.ByteCount();
        auto stored = record.data.TryAppend(name);
        if (stored) {
            stored = record.data.TryAppend(value);
        }

        if (stored) {
            stored = record.fields.TryPushBack(field);
        }

        if (!stored) {
            return stored;
        }
    }

    auto target =
        SharedPtr<RichTextLinkTarget>::TryMake(allocator_, allocator_, *this, links.Size());
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    record.target = Move(target.Value());
    return links.TryPushBack(Move(record));
}

void RichText::DetachLinkTargets() noexcept {
    for (LinkRecord& link : links_) {
        if (link.target) {
            link.target->Detach();
            (void)Element::RemoveChild(*link.target);
        }
    }
}

Span<const SharedPtr<Element>> RichText::HitTestChildren() const noexcept {
    // 초점 자식은 자식 목록 끝에 있다(Rebuild가 마지막에 붙인다).
    const Span<const SharedPtr<Element>> children = Element::HitTestChildren();
    const usize targets = links_.Size() < children.Size() ? links_.Size() : children.Size();
    return children.Slice(0, children.Size() - targets);
}

void RichText::SetOnLinkClicked(LinkClickedHandler&& handler) noexcept {
    onLinkClicked_ = Move(handler);
}

Result<void> RichText::SetLinkToolTips(bool enabled) noexcept {
    const bool previous = linkToolTips_;
    linkToolTips_ = enabled;
    auto installed = InstallToolTip();
    if (!installed) {
        linkToolTips_ = previous;
    }

    return installed;
}

usize RichText::LinkCount() const noexcept {
    return links_.Size();
}

RichTextLink RichText::Link(usize index) const noexcept {
    if (index >= links_.Size()) {
        return RichTextLink(index, {}, {});
    }

    const LinkRecord& link = links_[index];
    return RichTextLink(index, link.data.View(), link.fields.View());
}

Optional<Box2<float>> RichText::LinkBounds(usize index) const noexcept {
    Optional<Box2<float>> piece;
    if (index >= links_.Size() || clusterLinks_.IsEmpty()) {
        return piece;
    }

    // 첫 보이는 조각: 그 링크의 첫 보이는 클러스터부터 같은 줄에서 이어지는 것까지.
    ForEachVisibleCluster([&](usize cluster, const Box2<float>& box) noexcept {
        const bool inLink = cluster < clusterLinks_.Size() && clusterLinks_[cluster] == index;
        if (!piece) {
            if (inLink) {
                piece = box;
            }

            return true;
        }

        if (!inLink || !ContinuesPiece(*piece, box)) {
            return false;
        }

        piece->max.x = box.max.x;
        return true;
    });
    return piece;
}

usize RichText::HoveredLink() const noexcept {
    return hoveredLink_;
}

SharedPtr<Element> RichText::LinkTarget(usize index) const noexcept {
    return index < links_.Size() ? SharedPtr<Element>(links_[index].target) : SharedPtr<Element>{};
}

usize RichText::LinkAt(Vec2 window) const noexcept {
    Vec2 local;
    if (links_.IsEmpty() || !RichTextToLocal(GetGeometry(), window, local)) {
        return MaxSize;
    }

    usize found = MaxSize;
    ForEachVisibleCluster([&](usize cluster, const Box2<float>& box) noexcept {
        if (local.x < box.min.x || local.x >= box.max.x || local.y < box.min.y ||
            local.y >= box.max.y) {
            return true;
        }

        found = cluster < clusterLinks_.Size() ? clusterLinks_[cluster] : MaxSize;
        return false;
    });
    return found;
}

void RichText::SetHoveredLink(usize link) noexcept {
    if (link == hoveredLink_) {
        return;
    }

    hoveredLink_ = link;
    UpdateDecorations();
    // 툴팁 칸을 다시 달아 revision을 올린다 — Application이 앞 링크의 툴팁을 닫고 새로 연다.
    if (auto tip = InstallToolTip(); !tip) {
        Log::Warning(LogRichTextLink, "The rich text link tooltip could not be updated: {Error}",
                     ErrorCodeName(tip.Error()));
    }
}

void RichText::UpdateDecorations() noexcept {
    if (!label_ || baseDecorations_.Size() != clusterLinks_.Size()) {
        return;
    }

    Array<LabelDecoration> decorations(allocator_);
    auto copied = decorations.TryAppend(baseDecorations_.View());
    for (usize c = 0; copied && c < decorations.Size(); ++c) {
        const usize link = clusterLinks_[c];
        if (link == MaxSize || decorations[c].underline != LabelUnderline::Dotted) {
            continue;
        }

        if (link == hoveredLink_ || links_[link].target->HasFocus()) {
            decorations[c].underline = LabelUnderline::Solid;
        }
    }

    const Span<const text::TextCluster> clusters = label_->ShapedClusters();
    usize color = 0;
    for (usize c = 0; copied && c < decorations.Size() && c < clusters.Size(); ++c) {
        const usize start = c == 0 ? 0 : clusters[c - 1].byteEnd;
        while (color < colors_.Size() && colors_[color].end <= start) {
            ++color;
        }

        if (color < colors_.Size() && colors_[color].begin < clusters[c].byteEnd &&
            clusterLinks_[c] == MaxSize) {
            decorations[c].color = colors_[color].color;
        }
    }

    // 강조가 많아도 구간마다 그 자리의 클러스터만 본다.
    for (const TextByteRange& range : highlights_) {
        usize low = 0;
        usize high = clusters.Size();
        while (low < high) {
            const usize middle = low + (high - low) / 2;
            if (clusters[middle].byteEnd <= range.begin) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        for (usize c = low; copied && c < decorations.Size() && c < clusters.Size(); ++c) {
            if ((c == 0 ? 0 : clusters[c - 1].byteEnd) >= range.end) {
                break;
            }

            decorations[c].highlight = highlightColor_;
            decorations[c].highlightRadius = 0;
        }
    }

    if (copied) {
        copied = label_->SetDecorations(decorations.View());
    }

    if (!copied) {
        Log::Warning(LogRichTextLink, "The rich text decorations could not be updated: {Error}",
                     ErrorCodeName(copied.Error()));
    }
}

Result<void> RichText::SetHighlightRanges(Span<const TextByteRange> ranges,
                                          ColorRef color) noexcept {
    for (const TextByteRange& range : ranges) {
        if (range.begin > range.end || range.end > plain_.ByteCount()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    bool isSame =
        ranges.Size() == highlights_.Size() && (ranges.IsEmpty() || highlightColor_ == color);
    for (usize i = 0; isSame && i < ranges.Size(); ++i) {
        isSame = ranges[i].begin == highlights_[i].begin && ranges[i].end == highlights_[i].end;
    }

    if (isSame) {
        return Result<void>::Success();
    }

    Array<TextByteRange> next(allocator_);
    if (auto copied = next.TryAppend(ranges); !copied) {
        return copied;
    }

    highlights_ = Move(next);
    highlightColor_ = color;
    UpdateDecorations();
    InvalidatePaint();
    return Result<void>::Success();
}

Result<void> RichText::SetColorRanges(Span<const RichTextColorRange> colors) noexcept {
    usize reached = 0;
    for (const RichTextColorRange& range : colors) {
        if (range.begin < reached || range.begin > range.end || range.end > plain_.ByteCount() ||
            !range.color.IsValid()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        reached = range.end;
    }

    if (colors.IsEmpty() && colors_.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<RichTextColorRange> next(allocator_);
    if (auto copied = next.TryAppend(colors); !copied) {
        return copied;
    }

    colors_ = Move(next);
    UpdateDecorations();
    InvalidatePaint();
    return Result<void>::Success();
}

Optional<Box2<float>> RichText::RangeBounds(usize begin, usize end) const noexcept {
    Optional<Box2<float>> piece;
    if (!label_) {
        return piece;
    }

    const Span<const text::TextCluster> clusters = label_->ShapedClusters();
    ForEachVisibleCluster([&](usize cluster, const Box2<float>& box) noexcept {
        const usize start =
            cluster == 0 || cluster > clusters.Size() ? 0 : clusters[cluster - 1].byteEnd;
        const bool inside =
            cluster < clusters.Size() && begin < clusters[cluster].byteEnd && start < end;
        if (!piece) {
            if (inside) {
                piece = box;
            }

            return true;
        }

        if (!inside || !ContinuesPiece(*piece, box)) {
            return false;
        }

        piece->max.x = box.max.x;
        return true;
    });
    return piece;
}

void RichText::OnLinkFocusChanged() noexcept {
    UpdateDecorations();
    InvalidatePaint();
}

Result<void> RichText::ActivateLink(usize index) noexcept {
    if (index >= links_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 콜백이 마크업을 바꿀 수 있어 href·id를 먼저 복사한다. 콜백이 이 요소를 트리에서 떼어도 끝까지
    // 살아 있게 붙잡는다.
    const SharedPtr<Element> keep = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    (void)keep;
    String href(allocator_);
    String id(allocator_);
    {
        const RichTextLink link = Link(index);
        auto copied = href.TryAssign(link.Href());
        if (copied) {
            copied = id.TryAssign(link.Id());
        }

        if (!copied) {
            return copied;
        }

        if (onLinkClicked_.IsBound() && onLinkClicked_.Execute(link)) {
            return Result<void>::Success();
        }
    }

    if (href.View().IsEmpty()) {
        Log::Warning(LogRichTextLink,
                     "The rich text link '{Id}' has no href and the click callback did not "
                     "handle it",
                     id.View());
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const UiHostServices* host = FindUiHostServices();
    LinkService* service = host ? host->Link().Get() : nullptr;
    if (!service) {
        Log::Warning(LogRichTextLink, "No link service is attached; the link {Url} was not opened",
                     href.View());
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto opened = service->OpenLink(href.View());
    if (!opened) {
        Log::Warning(LogRichTextLink, "The rich text link {Url} could not be opened: {Error}",
                     href.View(), ErrorCodeName(opened.Error()));
    }

    return opened;
}

Result<void> RichText::InstallToolTip() noexcept {
    // 툴팁 칸은 늘 단다 — href 툴팁을 꺼도 잘린 글자의 전체 글자 툴팁은 남는다(27.9절).
    return SetOwnToolTipFactory(
        ToolTipFactory::CreateLambda([this]() noexcept { return MakeLinkToolTip(); }));
}

Result<SharedPtr<Element>> RichText::MakeLinkToolTip() noexcept {
    // href가 있는 링크 위면 href다(27.7절). 아니면 말줄임으로 잘렸을 때 전체 글자다(27.9절 —
    // 레이블은 hover 소유자가 아니라 RichText가 대신 만든다). 둘 다 아니면 툴팁이
    // 없다(Application은 실패한 factory를 띄우지 않는다).
    const StringView href =
        linkToolTips_ && hoveredLink_ < links_.Size() ? Link(hoveredLink_).Href() : StringView{};
    if (href.IsEmpty() || !shaper_) {
        return MakeFullTextToolTip();
    }

    // href는 값이지만 묶는다 — 툴팁 안(트리 안)이라 열린 채 글꼴 언어가 바뀌어도 스스로 다시
    // 셰이핑한다(Docs/Design/Localization 9.3절 LZ3f4).
    Text text = Text::FromValue(href);
    auto tip = SharedPtr<ToolTip>::TryMake(allocator_, allocator_);
    if (!text.IsValid() || !tip) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
    }

    auto label = MakePlainLabel(allocator_, shaper_, text, ToolTipTextSize(*this));
    if (!label) {
        return Result<SharedPtr<Element>>::Failure(label.Error());
    }

    if (auto made = tip.Value()->Construct({.text = Move(label.Value())}); !made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    return Result<SharedPtr<Element>>::Success(Move(tip.Value()));
}

Result<SharedPtr<Element>> RichText::MakeFullTextToolTip() noexcept {
    // 드러내는 중에는 남은 글자가 툴팁으로 먼저 보이지 않게 만들지 않는다(53.9.4절).
    if (!label_ || !shaper_ || !label_->IsTruncated() || label_->IsPartlyRevealed()) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::NotFound);
    }

    // 레이블 글리프 복사는 인라인 객체 자리가 비므로 같은 마크업을 새 RichText로 다시 짓는다 —
    // 아이콘·Element·run 색·바탕이 그대로다. 글자색은 툴팁 글자색, 줄바꿈은 툴팁 폭·원본 방식이다.
    // 스타일 집합은 원본과 똑같이 둔다(Initialize가 단 기본 집합을 비운다 — 원본이 기본을 지웠으면
    // 사본에도 없다).
    const ToolTipStyle& tipStyle = FindStyle<ToolTipStyle>(ToolTipStyleName, DefaultToolTipStyle());
    auto copy = SharedPtr<RichText>::TryMake(allocator_, allocator_, shaper_);
    auto tip = SharedPtr<ToolTip>::TryMake(allocator_, allocator_);
    if (!copy || !tip) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
    }

    RichText& full = *copy.Value();
    TextStyle style = style_;
    style.color = tipStyle.text.color;
    auto made = full.Initialize(style);
    // 태그 없는 글자는 툴팁 글자색이다(위 style과 같다).
    full.baseRun_ = baseRun_;
    full.baseRun_.color = {};
    if (made) {
        full.Styles().Clear();
        made = full.Styles().AddAll(styles_);
    }

    for (usize index = 0; made && index < decorators_.Size(); ++index) {
        made = full.AddDecorator(decorators_[index]);
    }

    if (made) {
        made = full.SetLayoutOptions(tipStyle.wrapWidth, text::TextAlignment::Left, true,
                                     label_->GetWrapPolicy());
    }

    if (made) {
        made = full.SetText(text_);
    }

    if (made) {
        // 스타일은 정하지 않는다 — 열려 있는 동안 테마가 바뀌어도 상자(여백·바탕)는 활성
        // "ToolTip"을 따른다(안쪽 사본의 글자색·줄바꿈 폭은 만들 때 찾은 값이다).
        made = tip.Value()->Construct({.content = Move(copy.Value())});
    }

    if (!made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    return Result<SharedPtr<Element>>::Success(Move(tip.Value()));
}

input::MouseCursor RichText::QueryMouseCursor(Vec2 position) const noexcept {
    return LinkAt(position) != MaxSize ? input::MouseCursor::Hand : input::MouseCursor::Arrow;
}

PointerReply RichText::OnPointerEvent(const PointerEvent& event) noexcept {
    // 오른쪽 누름은 문맥 메뉴다(선택이 켜져 있을 때 — 27.8절).
    if ((rightPressed_ && event.pointerId == rightPointer_ && event.userId == rightUser_) ||
        (event.source == PointerSource::Mouse && event.button == input::MouseButton::Right &&
         (event.type == PointerEventType::Down || event.type == PointerEventType::Up))) {
        return OnRightPointer(event);
    }

    const bool samePointer = (pressedLink_ != MaxSize || selecting_) &&
                             event.source == pressSource_ && event.userId == pressUser_ &&
                             event.pointerId == pressPointer_;
    switch (event.type) {
    case PointerEventType::Move: {
        if (samePointer && pressedLink_ != MaxSize && !pressDragged_ &&
            (event.position - pressPosition_).LengthSquared() >
                PointerDragThreshold * PointerDragThreshold) {
            // 문턱을 넘으면 링크를 열지 않는다. 선택이 켜져 있으면 누른 자리부터 선택이다(27.8절).
            pressDragged_ = true;
            if (selectable_) {
                pressedLink_ = MaxSize;
                selecting_ = true;
                selectionUnit_ = SelectionUnit::Cluster;
                SetSelectionPoints(pressOffset_, PointerOffset(event.position));
            }
        } else if (samePointer && selecting_) {
            const usize offset = PointerOffset(event.position);
            usize begin = 0;
            usize end = 0;
            if (selectionUnit_ != SelectionUnit::Cluster &&
                UnitAt(offset, selectionUnit_, begin, end)) {
                ExtendUnitSelection(begin, end);
            } else if (selectionUnit_ == SelectionUnit::Cluster) {
                SetSelectionPoints(selectionAnchor_, offset);
            }
        }

        if (event.source == PointerSource::Mouse) {
            SetHoveredLink(LinkAt(event.position));
        }

        return {.handled = samePointer};
    }

    case PointerEventType::Down: {
        if (event.button != input::MouseButton::Left || pressedLink_ != MaxSize || selecting_) {
            return {};
        }

        const usize link = LinkAt(event.position);
        if (link == MaxSize && !selectable_) {
            return {};
        }

        pressPosition_ = event.position;
        pressSource_ = event.source;
        pressUser_ = event.userId;
        pressPointer_ = event.pointerId;
        pressDragged_ = false;
        if (link != MaxSize) {
            pressedLink_ = link;
            pressOffset_ = selectable_ ? PointerOffset(event.position) : 0;
            if (event.source == PointerSource::Mouse) {
                SetHoveredLink(link);
            }
        } else {
            BeginSelection(event, PointerOffset(event.position));
        }

        return {.handled = true, .capture = true};
    }

    case PointerEventType::Up: {
        if (!samePointer || event.button != input::MouseButton::Left) {
            return {};
        }

        if (selecting_) {
            selecting_ = false;
            return {.handled = true};
        }

        const usize link = pressedLink_;
        const bool dragged = pressDragged_;
        pressedLink_ = MaxSize;
        // 같은 링크 위에서 끌지 않고 놓으면 연다(실패는 ActivateLink·서비스가 로그로 남긴다).
        if (!dragged && LinkAt(event.position) == link) {
            (void)ActivateLink(link);
        }

        return {.handled = true};
    }

    case PointerEventType::Cancel:
        if (samePointer) {
            pressedLink_ = MaxSize;
            selecting_ = false;
        }

        return {};
    case PointerEventType::Wheel:
        return {};
    }

    return {};
}

void RichText::OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept {
    if (source == pressSource_ && user == pressUser_ && pointer == pressPointer_) {
        pressedLink_ = MaxSize;
        selecting_ = false;
    }

    if (rightPressed_ && user == rightUser_ && pointer == rightPointer_) {
        rightPressed_ = false;
    }
}

void RichText::OnMouseLeave(uint32) noexcept {
    SetHoveredLink(MaxSize);
}

Result<void> RichText::PaintLinkFocus(PaintList& list, int32 layer) const noexcept {
    for (usize i = 0; i < links_.Size(); ++i) {
        if (!links_[i].target->IsFocusOutlineVisible()) {
            continue;
        }

        const StyleBrush& brush = FocusOutlineStyle();
        if (brush.mode == BrushMode::None) {
            return Result<void>::Success();
        }

        const auto resolved = brush.Resolve(list.Theme(), list.ColorContext());
        Result<void> painted = Result<void>::Success();
        Optional<Box2<float>> piece;
        const auto flush = [&]() noexcept {
            if (piece && painted) {
                const Vec2 size = piece->max - piece->min;
                painted = list.TryAddBrush(
                    GetGeometry().MakeChild(size, {1, 0, 0, 1, piece->min.x, piece->min.y}, {}, {}),
                    resolved, LinearColor{1, 1, 1, 1}, layer);
            }

            piece = Optional<Box2<float>>{};
        };
        // 그 링크의 보이는 조각(같은 줄에서 이어지는 클러스터)마다 외곽선을 그린다.
        ForEachVisibleCluster([&](usize cluster, const Box2<float>& box) noexcept {
            const bool inLink = cluster < clusterLinks_.Size() && clusterLinks_[cluster] == i;
            if (piece && (!inLink || !ContinuesPiece(*piece, box))) {
                flush();
            }

            if (inLink) {
                if (piece) {
                    piece->max.x = box.max.x;
                } else {
                    piece = box;
                }
            }

            return true;
        });
        flush();
        if (!painted) {
            return painted;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
