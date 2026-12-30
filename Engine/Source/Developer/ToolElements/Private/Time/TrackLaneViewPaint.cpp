#include "TimePaint.h"
#include "TrackLaneMetrics.h"

#include <ToolElements/Editing/LabelPool.h>
#include <ToolElements/Curves/CurveIcons.h>
#include <ToolElements/Time/TrackLaneSource.h>
#include <ToolElements/Time/TrackLaneView.h>

// 트랙 화면의 그리기다(Docs/Design/UiToolkit 53.12.8절). 배치는 TrackLaneView.cpp에 있다.

namespace rocks::ui {

namespace {

// 행 바탕과 세로선의 불투명도다(글자색에 곱한다).
constexpr float LaneFillAlpha = 0.04f;
constexpr float LaneGridAlpha = 0.10f;
constexpr float BarRadius = 3;
constexpr float BarOutline = 1;
constexpr float BarSelectedOutline = 2;
constexpr float BarFillAlpha = 0.75f;
constexpr float ReadOnlyAlpha = 0.5f;
constexpr float KeyBorder = 1;
constexpr float MarkerLineWidth = 1;
constexpr float SnapLineWidth = 1;
constexpr float InsertMarkWidth = 2;
constexpr float MarqueeFillAlpha = 0.15f;
constexpr float MarqueeEdgeAlpha = 0.8f;

VectorImageKey KeyIcon(CurveInterp interp) noexcept {
    switch (interp) {
    case CurveInterp::Constant:
        return icons::CurveKeyConstant;
    case CurveInterp::Linear:
        return icons::CurveKeyLinear;
    case CurveInterp::Cubic:
        break;
    }

    return icons::CurveKeyCubic;
}

} // namespace

Result<void> TrackLaneView::PaintBar(PaintList& list, const ShownLane& lane, const ShownItem& shown,
                                     int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    const TrackItem& item = shown.item;
    const Box2<float> box = BoxOf(lane, shown);
    const Geometry bar =
        geometry.MakeChild(box.max - box.min, {1, 0, 0, 1, box.min.x, box.min.y}, {}, {});
    const bool selected = selection_.Contains(item.id);
    const float alpha = item.readOnly || lane.style.readOnly ? ReadOnlyAlpha : 1.0f;
    const LinearColor fill = item.color.Resolve(list.Theme(), list.ColorContext());
    LinearColor outline = fill;
    if (selected || hovered_.id == item.id) {
        outline = list.Theme().Get(selected ? ThemeSlot::ForegroundHover : ThemeSlot::Foreground);
    }

    auto painted =
        list.TryAddBrush(bar,
                         Brush::RoundedBox(WithAlpha(fill, BarFillAlpha * alpha), BarRadius,
                                           WithAlpha(outline, selected ? 1.0f : alpha),
                                           selected ? BarSelectedOutline : BarOutline),
                         {1, 1, 1, 1}, layer);
    return painted ? PaintName(list, lane, shown, layer) : Move(painted);
}

Result<void> TrackLaneView::PaintName(PaintList& list, const ShownLane& lane,
                                      const ShownItem& shown, int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    float left = ContentLeft(lane, shown);
    if (shown.showsIcon) {
        const Box2<float> box = IconBoxOf(lane, shown);
        if (auto painted = list.TryAddBrush(
                geometry.MakeChild(TrackItemIconSize, {1, 0, 0, 1, box.min.x, box.min.y}, {}, {}),
                Brush::Vector(shown.item.icon, TrackItemIconSize),
                shown.item.iconColor.Resolve(list.Theme(), list.ColorContext()), layer);
            !painted) {
            return painted;
        }

        left = box.max.x + TrackIconGap;
    }

    if (shown.label < 0) {
        return Result<void>::Success();
    }

    const usize label = static_cast<usize>(shown.label);
    const Box2<float> box = BoxOf(lane, shown);
    const Vec2 size = labels_->SizeAt(label);
    if (size.x <= shown.nameWidth && size.y <= box.max.y - box.min.y) {
        return labels_->PaintOne(list, label, layer);
    }

    // 이름은 막대의 끝이나 다음 항목 앞에서 자른다. 키의 이름은 키보다 높을 수 있다.
    const float height = shown.item.kind == TrackItemKind::Key
                             ? math::Max(size.y, box.max.y - box.min.y)
                             : box.max.y - box.min.y;
    const float top = (box.min.y + box.max.y - height) * 0.5f;
    if (auto clipped = list.PushClip(
            geometry.MakeChild({shown.nameWidth, height}, {1, 0, 0, 1, left, top}, {}, {}));
        !clipped) {
        return clipped;
    }

    auto painted = labels_->PaintOne(list, label, layer);
    list.PopClip();
    return painted;
}

Result<void> TrackLaneView::PaintKeys(PaintList& list, const ShownLane& lane,
                                      int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    const LinearColor backing = list.Theme().Get(ThemeSlot::Recessed);
    const LinearColor selectedInk = list.Theme().Get(ThemeSlot::ForegroundHover);
    const auto icon = [&](Vec2 center, Vec2 extent, VectorImageKey image,
                          LinearColor color) noexcept {
        const Vec2 at = center - extent * 0.5f;
        return list.TryAddBrush(geometry.MakeChild(extent, {1, 0, 0, 1, at.x, at.y}, {}, {}),
                                Brush::Vector(image, extent), color, layer);
    };
    const Vec2 border{KeyBorder, KeyBorder};
    const auto paint = [&](const ShownItem& shown) noexcept {
        const TrackItem& item = shown.item;
        const Box2<float> box = BoxOf(lane, shown);
        const Vec2 center = (box.min + box.max) * 0.5f;
        const Vec2 extent =
            hovered_.id == item.id ? icons::CurveKeySize + border * 2 : icons::CurveKeySize;
        const VectorImageKey image = KeyIcon(item.interp);
        const float alpha = item.readOnly || lane.style.readOnly ? ReadOnlyAlpha : 1.0f;
        if (auto painted = icon(center, extent + border * 2, image, backing); !painted) {
            return painted;
        }

        return icon(center, extent, image,
                    selection_.Contains(item.id)
                        ? selectedInk
                        : WithAlpha(item.color.Resolve(list.Theme(), list.ColorContext()), alpha));
    };
    // 같은 픽셀에 몰린 키는 하나만 그린다. 가리킨 것, 고른 것, 맨 위(뒤)의 것 순서로 고른다.
    const auto rank = [&](TrackItemId id) noexcept {
        return hovered_.id == id ? 2 : selection_.Contains(id) ? 1 : 0;
    };
    const ShownItem* top = nullptr;
    float first = 0;
    for (const ShownItem& shown : lane.items) {
        if (shown.item.kind != TrackItemKind::Key) {
            continue;
        }

        const float left = BoxOf(lane, shown).min.x;
        if (top != nullptr && math::Abs(left - first) < 1) {
            top = rank(shown.item.id) >= rank(top->item.id) ? &shown : top;
            continue;
        }

        if (top != nullptr) {
            if (auto painted = paint(*top); !painted) {
                return painted;
            }
        }

        top = &shown;
        first = left;
    }

    return top != nullptr ? paint(*top) : Result<void>::Success();
}

Result<void> TrackLaneView::PaintKeyNames(PaintList& list, const ShownLane& lane,
                                          int32 layer) const noexcept {
    for (const ShownItem& shown : lane.items) {
        if (shown.item.kind != TrackItemKind::Key) {
            continue;
        }

        if (auto painted = PaintName(list, lane, shown, layer); !painted) {
            return painted;
        }
    }

    return Result<void>::Success();
}

Result<void> TrackLaneView::PaintMarkers(PaintList& list, int32 layer) const noexcept {
    const Vec2 size = GetGeometry().size;
    const TimePixels pixels(*scale_, size.x);
    const LinearColor selectedInk = list.Theme().Get(ThemeSlot::ForegroundHover);
    const double total = laneTops_.IsEmpty() ? 0 : laneTops_[laneTops_.Size() - 1];
    const float bottom = math::Min(static_cast<float>(total - scroll_), size.y);
    for (const MarkerLine& line : markerLines_) {
        const float x = math::Round(pixels.X(line.time));
        const LinearColor color = selection_.Contains(line.id)
                                      ? selectedInk
                                      : line.color.Resolve(list.Theme(), list.ColorContext());
        if (auto painted = PaintSolid(list, GetGeometry(),
                                      {{x, line.top}, {x + MarkerLineWidth, bottom}}, color, layer);
            !painted) {
            return painted;
        }
    }

    for (const ShownLane& lane : lanes_) {
        for (const ShownItem& shown : lane.items) {
            if (shown.item.kind != TrackItemKind::Marker || lane.style.sourcePainted) {
                continue;
            }

            if (auto painted = PaintBar(list, lane, shown, layer); !painted) {
                return painted;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> TrackLaneView::PaintSourceLane(PaintList& list, const ShownLane& lane,
                                            int32 layer) const noexcept {
    // 읽은 뒤에 바뀐 소스라면 줄의 번호가 맞지 않을 수 있다. 다음 프레임에 다시 읽고 그린다.
    const float height = lane.height - LaneSeparator;
    if (source_ == nullptr || source_->Revision() != revision_ || height <= 0) {
        return Result<void>::Success();
    }

    const Geometry area =
        GetGeometry().MakeChild({GetGeometry().size.x, height}, {1, 0, 0, 1, 0, lane.top}, {}, {});
    if (auto clipped = list.PushClip(area); !clipped) {
        return clipped;
    }

    auto painted = source_->PaintLane(lane.index, list, area, scale_->Range(), layer);
    list.PopClip();
    return painted;
}

Result<void> TrackLaneView::PaintGuides(PaintList& list, int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    const TimePixels pixels(*scale_, geometry.size.x);
    const LinearColor primary = list.Theme().Get(ThemeSlot::Primary);
    if (insertMark_) {
        for (const ShownLane& lane : lanes_) {
            if (lane.index != insertMark_->lane) {
                continue;
            }

            const float x = math::Round(pixels.X(insertMark_->time) - InsertMarkWidth * 0.5f);
            if (auto painted =
                    PaintSolid(list, geometry,
                               {{x, lane.top},
                                {x + InsertMarkWidth,
                                 lane.top + math::Max(lane.height - LaneSeparator, 0.0f)}},
                               primary, layer);
                !painted) {
                return painted;
            }
        }
    }

    if (!snapLine_) {
        return Result<void>::Success();
    }

    const float x = math::Round(pixels.X(*snapLine_));
    return PaintSolid(list, geometry, {{x, 0}, {x + SnapLineWidth, geometry.size.y}}, primary,
                      layer);
}

Result<void> TrackLaneView::OnPaint(PaintList& list, int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    const Vec2 size = geometry.size;
    const ThemeColors& theme = list.Theme();
    auto painted =
        PaintSolid(list, geometry, {{0, 0}, size}, theme.Get(ThemeSlot::Recessed), layer);
    if (!painted || !scale_ || size.x <= 0) {
        return painted;
    }

    const LinearColor ink = theme.Get(ThemeSlot::Foreground);
    for (usize i = 0; painted && i < lanes_.Size(); ++i) {
        const ShownLane& lane = lanes_[i];
        const float bottom = lane.top + lane.height - LaneSeparator;
        if (bottom > lane.top) {
            painted = PaintSolid(list, geometry, {{0, lane.top}, {size.x, bottom}},
                                 WithAlpha(ink, LaneFillAlpha), layer);
        }
    }

    const TimePixels pixels(*scale_, size.x);
    for (usize i = 0; painted && i < ticks_.Size(); ++i) {
        if (ticks_[i].major) {
            const float x = math::Round(pixels.X(ticks_[i].time));
            painted = PaintSolid(list, geometry, {{x, 0}, {x + 1, size.y}},
                                 WithAlpha(ink, LaneGridAlpha), layer);
        }
    }

    for (usize i = 0; painted && i < lanes_.Size(); ++i) {
        const ShownLane& lane = lanes_[i];
        if (lane.caption >= 0) {
            painted = labels_->PaintOne(list, static_cast<usize>(lane.caption), layer);
        }

        if (lane.style.sourcePainted) {
            painted = painted ? PaintSourceLane(list, lane, layer) : Move(painted);
            continue;
        }

        for (const ShownItem& shown : lane.items) {
            if (painted && shown.item.kind == TrackItemKind::Bar) {
                painted = PaintBar(list, lane, shown, layer);
            }
        }

        if (painted) {
            painted = PaintKeys(list, lane, layer);
        }

        if (painted && lane.style.keyNames) {
            painted = PaintKeyNames(list, lane, layer);
        }
    }

    if (painted) {
        painted = PaintMarkers(list, layer);
    }

    if (painted) {
        painted = PaintOutsidePlayRange(list, geometry, *scale_, layer);
    }

    if (painted) {
        painted = PaintGuides(list, layer);
    }

    return painted && gesture_ == Gesture::Marquee ? PaintMarquee(list, layer) : Move(painted);
}

Result<void> TrackLaneView::PaintMarquee(PaintList& list, int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    const LinearColor primary = list.Theme().Get(ThemeSlot::Primary);
    const Vec2 low{math::Min(pressAt_.x, dragAt_.x), math::Min(pressAt_.y, dragAt_.y)};
    const Vec2 high{math::Max(pressAt_.x, dragAt_.x), math::Max(pressAt_.y, dragAt_.y)};
    auto painted =
        PaintSolid(list, geometry, {low, high}, WithAlpha(primary, MarqueeFillAlpha), layer);
    const Vec2 outline[] = {low, {high.x, low.y}, high, {low.x, high.y}, low};
    return painted ? list.TryAddLines(geometry, outline,
                                      {.color = WithAlpha(primary, MarqueeEdgeAlpha),
                                       .thickness = 1,
                                       .antialias = false},
                                      layer)
                   : Move(painted);
}

} // namespace rocks::ui
