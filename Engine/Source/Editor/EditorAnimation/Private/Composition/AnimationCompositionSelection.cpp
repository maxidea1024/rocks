#include "AnimationCompositionSelection.h"

#include "../EditorAnimationLog.h"
#include "../Timeline/AnimationTimelineView.h"
#include "AnimationCompositionEdits.h"
#include "AnimationCompositionItem.h"
#include "AnimationCompositionTracks.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <ToolElements/Time/TrackLaneView.h>

namespace rocks::editor {

namespace animation_composition_selection {

void ShowAllRows(AnimationTimelineView& timeline, AnimationCompositionTracks& tracks) noexcept {
    timeline.ClearFilter();
    tracks.ShowAllRows();
    timeline.Lanes().Refresh();
}

} // namespace animation_composition_selection

Result<void> ReadAnimationCompositionSelection(const ui::TrackLaneView& lanes,
                                               const AnimationCompositionEdits& edits,
                                               AnimationCompositionSelection& out) noexcept {
    out.sections.Clear();
    out.segments.Clear();
    Result<void> done = Result<void>::Success();
    lanes.ForEachSelected([&](ui::TrackItemId id) noexcept {
        const uint32 number = NumberOfTrackItem(id);
        if (!done) {
            return;
        }

        if (KindOfTrackItem(id) == AnimationCompositionItemKind::Section) {
            const Optional<uint32> section = edits.FindSection(number);
            done = section ? out.sections.TryPushBack(*section) : Move(done);
        } else if (KindOfTrackItem(id) == AnimationCompositionItemKind::Segment) {
            const auto segment = edits.FindSegment(number);
            done = segment ? out.segments.TryPushBack(*segment) : Move(done);
        }
    });
    out.sections.Sort();
    // 줄의 세그먼트는 시작 순서로 놓여 있다.
    out.segments.Sort([](const AnimationCompositionSegmentIndex& left,
                         const AnimationCompositionSegmentIndex& right) noexcept {
        return left.track != right.track ? left.track < right.track : left.segment < right.segment;
    });
    return done;
}

void SelectAnimationCompositionItems(AnimationTimelineView& timeline,
                                     AnimationCompositionTracks& tracks,
                                     Span<const ui::TrackItemId> items) noexcept {
    if (items.IsEmpty()) {
        return;
    }

    ui::TrackLaneView& lanes = timeline.Lanes();
    lanes.Refresh();
    ui::TrackItem item;
    for (const ui::TrackItemId id : items) {
        if (!tracks.FindItem(id, item)) {
            animation_composition_selection::ShowAllRows(timeline, tracks);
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

    if (const auto lane = tracks.FindItem(items[0], item)) {
        timeline.RevealLane(lane.Value());
        timeline.RevealTime(item.start);
    }
}

void ShowAnimationCompositionTrack(AnimationTimelineView& timeline,
                                   AnimationCompositionTracks& tracks, uint32 track) noexcept {
    timeline.Lanes().Refresh();
    if (!tracks.LaneOfTrack(track)) {
        animation_composition_selection::ShowAllRows(timeline, tracks);
    }

    if (const Optional<usize> lane = tracks.LaneOfTrack(track)) {
        timeline.RevealLane(*lane);
    }
}

} // namespace rocks::editor
