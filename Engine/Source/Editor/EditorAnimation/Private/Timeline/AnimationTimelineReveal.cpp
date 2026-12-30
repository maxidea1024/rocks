#include "AnimationTimelineReveal.h"

#include "../EditorAnimationLog.h"
#include "AnimationTimelineRowSource.h"
#include "AnimationTimelineView.h"

#include <Core/Diagnostics/Log.h>
#include <ToolElements/Time/TrackLaneView.h>

namespace rocks::editor {

namespace animation_timeline_reveal {

void ShowAllRows(AnimationTimelineView& timeline, AnimationTimelineRowSource& rows) noexcept {
    timeline.ClearFilter();
    rows.ShowAllRows();
    timeline.Lanes().Refresh();
}

} // namespace animation_timeline_reveal

Optional<usize> FindAnimationTimelineRow(const AnimationTimelineRowSource& rows,
                                         ui::TrackItemId row) noexcept {
    const usize count = row == ui::TrackItemId::None ? 0 : rows.LaneCount();
    for (usize lane = 0; lane < count; ++lane) {
        if (rows.RowAt(lane).id == row) {
            return Optional<usize>(lane);
        }
    }

    return {};
}

void SelectAnimationTimelineItems(AnimationTimelineView& timeline, AnimationTimelineRowSource& rows,
                                  Span<const ui::TrackItemId> items) noexcept {
    if (items.IsEmpty()) {
        return;
    }

    ui::TrackLaneView& lanes = timeline.Lanes();
    lanes.Refresh();
    ui::TrackItem item;
    for (const ui::TrackItemId id : items) {
        if (!rows.FindItem(id, item)) {
            animation_timeline_reveal::ShowAllRows(timeline, rows);
            break;
        }
    }

    ui::SelectMode mode = ui::SelectMode::Replace;
    for (const ui::TrackItemId id : items) {
        if (auto selected = lanes.Select(id, mode); !selected) {
            Log::Warning(LogEditorAnimation, "The timeline item could not be selected: {Error}",
                         ErrorCodeName(selected.Error()));
            return;
        }

        mode = ui::SelectMode::Add;
    }

    if (const auto lane = rows.FindItem(items[0], item)) {
        timeline.RevealLane(lane.Value());
        timeline.RevealTime(item.start);
    }
}

void ShowAnimationTimelineRow(AnimationTimelineView& timeline, AnimationTimelineRowSource& rows,
                              ui::TrackItemId row) noexcept {
    timeline.Lanes().Refresh();
    if (!FindAnimationTimelineRow(rows, row)) {
        animation_timeline_reveal::ShowAllRows(timeline, rows);
    }

    if (const Optional<usize> lane = FindAnimationTimelineRow(rows, row)) {
        timeline.RevealLane(*lane);
    }
}

} // namespace rocks::editor
