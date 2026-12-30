#include "TimePixels.h"
#include "TrackLaneMetrics.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/Time/TrackLaneView.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 겹치는 표시를 하나로 모으는 곳이다(TrackLane::joinsMarkers — Docs/Design/UiToolkit 53.12.8절).

namespace rocks::ui {

namespace track_lane_view_markers {

// 모은 상자의 툴팁에 적는 줄의 수다. 나머지는 수만 적는다.
constexpr usize ToolTipLines = 10;
// 처음과 마지막 이름을 잇는 글자의 수다.
constexpr uint32 DashCharacters = 1;

constexpr TextLiteral JoinedNameText = Invariant("{First}\xE2\x80\x93{Last}");
constexpr TextLiteral MoreText =
    Loc("ToolElements.TrackLanes.MoreMarkers", "{Count, plural, one {# more} other {# more}}",
        {.note = "Last line of the tooltip of a timeline box that stands for many items. {Count} "
                 "is how many items are not listed."});

// 시간 순서로 늘어놓은 표시 하나다.
struct Marker {
    // 읽은 항목의 자리다.
    usize item = 0;
    double time = 0;
    uint32 characters = 0;
};

// 상자 하나로 보일 표시들이다. first와 last는 늘어놓은 순서다.
struct MarkerGroup {
    usize first = 0;
    usize last = 0;
    // 0초에서 잰 픽셀이다.
    double x = 0;
    double width = 0;
};

// UTF-8 글의 글자 수다.
uint32 CountCharacters(StringView text) noexcept {
    uint32 count = 0;
    for (const char byte : text) {
        count += (static_cast<uint8>(byte) & 0xC0u) != 0x80u ? 1u : 0u;
    }

    return count;
}

} // namespace track_lane_view_markers

Result<void> TrackLaneView::JoinMarkers(Array<TrackItem>& items) noexcept {
    using namespace track_lane_view_markers;
    const float viewWidth = GetGeometry().size.x;
    const TimePixels pixels(*scale_, viewWidth);
    if (auto shaped = probe_->ShapeValue(*shaper_, "0", fontSize_); !shaped) {
        return shaped;
    }

    // 이름마다 재면 확대할 때마다 모든 이름을 새로 놓는다. 이름은 짧은 번호이므로 글자 수로
    // 어림한다. 0초에서 재므로 옆으로 넘겨도 같은 것끼리 모인다.
    const double character = static_cast<double>(probe_->ComputeDesiredSize(1).x);
    const auto widthOf = [&](uint32 characters) noexcept {
        return static_cast<double>(MarkerLabelGap * 2) + character * characters;
    };
    Array<Marker> markers(allocator_);
    if (auto reserved = markers.TryReserve(items.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < items.Size(); ++index) {
        if (items[index].kind != TrackItemKind::Marker) {
            continue;
        }

        scratch_.Clear();
        if (auto named = ResolveDisplayText(items[index].name, scratch_);
            !named && named.Error() == ErrorCode::OutOfMemory) {
            return named;
        }

        (void)markers.TryPushBack({index, items[index].start, CountCharacters(scratch_.View())});
    }

    markers.Sort([](const Marker& left, const Marker& right) noexcept {
        return left.time < right.time || (left.time == right.time && left.item < right.item);
    });
    const double perSecond = pixels.PerSecond();
    Array<MarkerGroup> groups(allocator_);
    const auto join = [&](MarkerGroup& group, usize last) noexcept {
        group.last = last;
        group.width =
            widthOf(markers[group.first].characters + DashCharacters + markers[last].characters);
    };
    for (usize index = 0; index < markers.Size(); ++index) {
        const double x = markers[index].time * perSecond;
        if (!groups.IsEmpty() && x < groups.Last().x + groups.Last().width) {
            join(groups.Last(), index);
        } else if (auto added =
                       groups.TryPushBack({index, index, x, widthOf(markers[index].characters)});
                   !added) {
            return added;
        }
    }

    // 화면의 오른쪽 끝에 걸친 상자는 왼쪽으로 넘어간다(BoxOf). 앞의 것을 덮으면 그것과 모은다.
    const double left = pixels.range.min * perSecond;
    const double right = left + static_cast<double>(viewWidth);
    usize edge = groups.Size();
    while (edge > 0 && groups[edge - 1].x > right) {
        --edge;
    }

    while (edge > 1) {
        const MarkerGroup& group = groups[edge - 1];
        MarkerGroup& before = groups[edge - 2];
        const bool goesLeft = group.x + group.width > right && group.x - group.width >= left;
        if (!goesLeft || group.x - group.width >= before.x + before.width) {
            break;
        }

        join(before, group.last);
        (void)groups.TryRemoveAt(edge - 1);
        --edge;
    }

    Array<TrackItem> shown(allocator_);
    for (const MarkerGroup& group : groups) {
        if (group.x + group.width < left || group.x > right) {
            continue;
        }

        TrackItem joined = Move(items[markers[group.first].item]);
        for (usize index = group.first + 1; index <= group.last; ++index) {
            if (!(items[markers[index].item].color == joined.color)) {
                joined.color = ColorRef::FromTheme(ThemeSlot::AccentGray);
                break;
            }
        }

        if (group.last > group.first) {
            const TrackItem& last = items[markers[group.last].item];
            String lines(allocator_);
            const usize count = group.last - group.first + 1;
            for (usize line = 0; line < math::Min(count, ToolTipLines); ++line) {
                const TrackItem& item =
                    line == 0 ? joined : items[markers[group.first + line].item];
                scratch_.Clear();
                (void)ResolveDisplayText(item.toolTip.IsEmpty() ? item.name : item.toolTip,
                                         scratch_);
                auto added = line > 0 ? lines.TryAppend("\n") : Result<void>::Success();
                added = added ? lines.TryAppend(scratch_.View()) : Move(added);
                if (!added) {
                    return added;
                }
            }

            if (count > ToolTipLines) {
                scratch_.Clear();
                (void)ResolveDisplayText(
                    MoreText.Format({{"Count", static_cast<int64>(count - ToolTipLines)}}),
                    scratch_);
                auto added = lines.TryAppend("\n");
                added = added ? lines.TryAppend(scratch_.View()) : Move(added);
                if (!added) {
                    return added;
                }
            }

            joined.name = JoinedNameText.Format({{"First", joined.name}, {"Last", last.name}});
            joined.toolTip = Text::FromValue(lines.View());
            joined.icon = {};
            joined.iconToolTip = {};
        }

        if (auto added = shown.TryPushBack(Move(joined)); !added) {
            return added;
        }
    }

    items = Move(shown);
    return Result<void>::Success();
}

} // namespace rocks::ui
