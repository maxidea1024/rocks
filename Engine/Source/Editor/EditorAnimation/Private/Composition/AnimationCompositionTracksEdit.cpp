#include "AnimationCompositionEdits.h"
#include "AnimationCompositionTracks.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

// 트랙 화면의 끌기와 지우기를 초안의 편집으로 바꾸는 곳이다(Docs/Design/AnimationComposition
// 13.14.4절).
namespace rocks::editor {

namespace animation_composition_tracks_edit {

constexpr StringView MoveSectionTitle = "Move Section";
constexpr StringView MoveSectionsTitle = "Move Sections";
constexpr StringView MoveSegmentTitle = "Move Segment";
constexpr StringView MoveSegmentsTitle = "Move Segments";
constexpr StringView TrimSegmentTitle = "Trim Segment";
constexpr StringView DeleteSectionTitle = "Delete Section";
constexpr StringView DeleteSectionsTitle = "Delete Sections";
constexpr StringView DeleteSegmentTitle = "Delete Segment";
constexpr StringView DeleteSegmentsTitle = "Delete Segments";
constexpr StringView DeleteItemsTitle = "Delete Items";

// 이보다 적게 옮긴 끝(초)은 그대로인 것으로 본다. 화면이 시작에 길이를 더해 끝을 구하므로 옮기지
// 않은 끝도 마지막 자리가 다를 수 있다.
constexpr double SameTime = 1.0e-9;

} // namespace animation_composition_tracks_edit

void AnimationCompositionTracks::BeginEdit(const Text& label) noexcept {
    (void)label;
    // 다른 화면이 연 묶음이면 끼어들지 않는다. 그동안의 쓰기는 모두 거절한다.
    isOpen_ = edits_.BeginEdit();
}

void AnimationCompositionTracks::EndEdit(bool applied) noexcept {
    if (isOpen_) {
        isOpen_ = false;
        edits_.EndEdit(applied);
    }

    pressed_ = ui::TrackItemId::None;
    follow_ = Follow::None;
    followOffset_ = 0.0;
    moving_.Clear();
}

bool AnimationCompositionTracks::CanMove(ui::TrackItemId pressed, ui::TrackItemId item,
                                         ui::TrackItemPart part) noexcept {
    const AnimationCompositionItemKind kind = KindOfTrackItem(item);
    const bool isBody = part == ui::TrackItemPart::Body || part == ui::TrackItemPart::Icon;
    if (kind == AnimationCompositionItemKind::Section) {
        const auto section = edits_.FindSection(NumberOfTrackItem(item));
        return isBody && section && *section != edits_.Draft().FirstSection() &&
               (pressed == ui::TrackItemId::None || KindOfTrackItem(pressed) == kind);
    }

    // 한 프레임으로는 순서가 바뀌지 않으므로 세그먼트는 키보드로 옮기지 않는다.
    if (kind != AnimationCompositionItemKind::Segment || KindOfTrackItem(pressed) != kind) {
        return false;
    }

    if (isBody) {
        return true;
    }

    const auto segment = item == pressed ? edits_.FindSegment(NumberOfTrackItem(item))
                                         : Optional<AnimationCompositionSegmentIndex>();
    return segment && edits_.Draft().CanTrimSegment(segment->track, segment->segment);
}

Result<void> AnimationCompositionTracks::ReadSnapTimes(ui::TrackItemId pressed,
                                                       Array<ui::TrackSnapTime>& out) noexcept {
    pressed_ = pressed;
    const AnimationCompositionDraft& draft = edits_.Draft();
    // 섹션끼리는 붙이지 않는다. 같은 시간의 두 섹션은 재생할 수 없다.
    if (snapping_.sections && KindOfTrackItem(pressed) != AnimationCompositionItemKind::Section) {
        for (uint32 section = 0; section < draft.Sections().Size(); ++section) {
            if (auto added = out.TryPushBack({draft.Sections()[section].startTime,
                                              ToTrackItemId(AnimationCompositionItemKind::Section,
                                                            edits_.SectionNumber(section))});
                !added) {
                return added;
            }
        }
    }

    for (uint32 track = 0; snapping_.segments && track < draft.TrackCount(); ++track) {
        const uint32 count = draft.SegmentCount(track);
        for (uint32 segment = 0; segment < count; ++segment) {
            const ui::TrackItemId id = ToTrackItemId(AnimationCompositionItemKind::Segment,
                                                     edits_.SegmentNumber(track, segment));
            const double start = draft.SegmentStart(track, segment);
            auto added = out.TryPushBack({start, id});
            added = added ? out.TryPushBack({start + draft.SegmentLength(track, segment), id})
                          : Move(added);
            if (!added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

void AnimationCompositionTracks::KeepRequired(Array<ui::TrackItemId>& items) noexcept {
    const AnimationCompositionDraft& draft = edits_.Draft();
    const ui::TrackItemId first = ToTrackItemId(AnimationCompositionItemKind::Section,
                                                edits_.SectionNumber(draft.FirstSection()));
    usize sections = 0;
    usize firstAt = items.Size();
    for (usize index = 0; index < items.Size(); ++index) {
        sections += KindOfTrackItem(items[index]) == AnimationCompositionItemKind::Section ? 1 : 0;
        firstAt = items[index] == first ? index : firstAt;
    }

    if (sections >= draft.Sections().Size() && firstAt < items.Size()) {
        (void)items.TryRemoveAt(firstAt);
    }
}

Result<void> AnimationCompositionTracks::CheckGroup() const noexcept {
    return isOpen_ && edits_.CanEdit() ? Result<void>::Success()
                                       : Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> AnimationCompositionTracks::Pick(ui::TrackItemId id, Picked& out) const noexcept {
    const uint32 number = NumberOfTrackItem(id);
    if (KindOfTrackItem(id) == AnimationCompositionItemKind::Section) {
        const auto section = edits_.FindStoredSection(number);
        return section ? out.sections.TryPushBack(*section)
                       : Result<void>::Failure(ErrorCode::NotFound);
    }

    const auto segment = KindOfTrackItem(id) == AnimationCompositionItemKind::Segment
                             ? edits_.FindStoredSegment(number)
                             : Optional<AnimationCompositionSegmentIndex>();
    return segment ? out.segments.TryPushBack(*segment)
                   : Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> AnimationCompositionTracks::MoveItems(Span<const ui::TrackItemPlace> places,
                                                   ui::EditChange change) noexcept {
    using namespace animation_composition_tracks_edit;
    auto done = CheckGroup();
    if (!done || places.Size() == 0) {
        return done;
    }

    Picked picked(GetAllocator());
    Array<ui::TrackItemId> ids(GetAllocator());
    // 화면은 항목마다 따로 프레임에 맞춘다. 누른 것의 이동량 하나를 모두에 써야 간격이 남는다.
    const ui::TrackItemPlace* lead = &places[0];
    for (const ui::TrackItemPlace& place : places) {
        if (!math::IsFinite(place.start) || !math::IsFinite(place.end) || place.end < place.start ||
            place.lane >= rows_.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        lead = place.id == pressed_ ? &place : lead;
        done = done ? Pick(place.id, picked) : Move(done);
        done = done ? ids.TryPushBack(place.id) : Move(done);
    }

    if (!done) {
        return done;
    }

    // 두 종류는 함께 옮기지 않는다(CanMove).
    if (!picked.sections.IsEmpty() && !picked.segments.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const AnimationCompositionDraft& stored = edits_.Stored();
    if (!picked.sections.IsEmpty()) {
        const uint32 section = *edits_.FindStoredSection(NumberOfTrackItem(lead->id));
        done = MoveSections(picked, lead->start - stored.Sections()[section].startTime);
    } else {
        const auto segment = *edits_.FindStoredSegment(NumberOfTrackItem(lead->id));
        const double start = stored.SegmentStart(segment.track, segment.segment);
        const double end = start + stored.SegmentLength(segment.track, segment.segment);
        const double startOffset = lead->start - start;
        const double endOffset = lead->end - end;
        const bool startMoved = math::Abs(startOffset) > SameTime;
        const bool endMoved = math::Abs(endOffset) > SameTime;
        done = places.Size() == 1 && startMoved != endMoved
                   ? TrimSegment(segment, startMoved ? startOffset : 0.0,
                                 endMoved ? endOffset : 0.0, change)
                   : MoveSegments(picked, startMoved ? startOffset : 0.0, change);
    }

    if (done) {
        moving_ = Move(ids);
    }

    return done;
}

Result<void> AnimationCompositionTracks::MoveSections(const Picked& picked,
                                                      double offset) noexcept {
    using namespace animation_composition_tracks_edit;
    const StringView title = picked.sections.Size() > 1 ? MoveSectionsTitle : MoveSectionTitle;
    follow_ = Follow::None;
    // 제자리면 처음 값과 비트까지 같아야 한다.
    if (offset == 0.0) {
        return edits_.Preview(title, {});
    }

    return edits_.Preview(title, AnimationCompositionDraftEdit::CreateLambda(
                                     [&picked, offset](AnimationCompositionDraft& draft) noexcept {
                                         return draft.MoveSections(picked.sections.View(), offset);
                                     }));
}

Result<void> AnimationCompositionTracks::MoveSegments(const Picked& picked, double offset,
                                                      ui::EditChange change) noexcept {
    using namespace animation_composition_tracks_edit;
    const StringView title = picked.segments.Size() > 1 ? MoveSegmentsTitle : MoveSegmentTitle;
    if (offset == 0.0) {
        follow_ = Follow::None;
        return edits_.Preview(title, {});
    }

    Array<uint32> segments(GetAllocator());
    auto moved = edits_.Preview(
        title, AnimationCompositionDraftEdit::CreateLambda(
                   [&picked, &segments, offset](AnimationCompositionDraft& draft) noexcept {
                       auto done = Result<void>::Success();
                       // 줄마다 같은 만큼 옮긴다.
                       for (uint32 track = 0; done && track < draft.TrackCount(); ++track) {
                           segments.Clear();
                           for (const AnimationCompositionSegmentIndex& segment : picked.segments) {
                               if (done && segment.track == track) {
                                   done = segments.TryPushBack(segment.segment);
                               }
                           }

                           if (done && !segments.IsEmpty()) {
                               done = draft.MoveSegments(track, segments.View(), offset);
                           }
                       }

                       return done;
                   }));
    if (moved) {
        follow_ = change == ui::EditChange::Interactive ? Follow::Move : Follow::None;
        followOffset_ = offset;
    }

    return moved;
}

Result<void> AnimationCompositionTracks::TrimSegment(AnimationCompositionSegmentIndex segment,
                                                     double startOffset, double endOffset,
                                                     ui::EditChange change) noexcept {
    using namespace animation_composition_tracks_edit;
    const bool isStart = startOffset != 0.0;
    const auto edge =
        isStart ? AnimationCompositionSegmentEdge::Front : AnimationCompositionSegmentEdge::Back;
    const double offset = isStart ? startOffset : endOffset;
    const bool follows = isStart && change == ui::EditChange::Interactive;
    auto trimmed = edits_.Preview(
        TrimSegmentTitle,
        AnimationCompositionDraftEdit::CreateLambda(
            [segment, edge, offset](AnimationCompositionDraft& draft) noexcept {
                return draft.TrimSegment(segment.track, segment.segment, edge, offset);
            }),
        follows ? AnimationCompositionShownTimes::Stored : AnimationCompositionShownTimes::Edited);
    if (trimmed) {
        follow_ = follows ? Follow::TrimStart : Follow::None;
    }

    return trimmed;
}

Result<void> AnimationCompositionTracks::RemoveItems(Span<const ui::TrackItemId> items) noexcept {
    using namespace animation_composition_tracks_edit;
    auto done = CheckGroup();
    Picked picked(GetAllocator());
    for (const ui::TrackItemId id : items) {
        done = done ? Pick(id, picked) : Move(done);
    }

    if (!done) {
        return done;
    }

    const usize sections = picked.sections.Size();
    const usize segments = picked.segments.Size();
    const StringView title = sections > 0 && segments > 0 ? DeleteItemsTitle
                             : sections > 0
                                 ? (sections > 1 ? DeleteSectionsTitle : DeleteSectionTitle)
                                 : (segments > 1 ? DeleteSegmentsTitle : DeleteSegmentTitle);
    // 세그먼트를 지우면 연결된 섹션이 움직이므로 섹션을 먼저 지운다.
    return edits_.Preview(title, AnimationCompositionDraftEdit::CreateLambda(
                                     [&picked](AnimationCompositionDraft& draft) noexcept {
                                         auto removed =
                                             picked.sections.IsEmpty()
                                                 ? Result<void>::Success()
                                                 : draft.RemoveSections(picked.sections.View());
                                         return removed && !picked.segments.IsEmpty()
                                                    ? draft.RemoveSegments(picked.segments.View())
                                                    : Move(removed);
                                     }));
}

} // namespace rocks::editor
