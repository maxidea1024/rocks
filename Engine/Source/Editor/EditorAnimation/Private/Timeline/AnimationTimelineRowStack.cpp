#include "AnimationTimelineRowStack.h"

#include <Core/Move.h>

namespace rocks::editor {

AnimationTimelineRowStack::AnimationTimelineRowStack(Allocator& allocator) noexcept
    : allocator_(allocator), parts_(allocator), filter_(allocator) {
}

AnimationTimelineRowStack::~AnimationTimelineRowStack() noexcept = default;

Result<void> AnimationTimelineRowStack::Initialize(Args&& args) noexcept {
    if (!parts_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    uint32 kinds = 0;
    bool isValid = !args.parts.IsEmpty() && args.beginGroup.IsBound() && args.endGroup.IsBound() &&
                   args.removeItems.IsBound();
    for (const Part& part : args.parts) {
        isValid = isValid && part.source != nullptr && (kinds & part.kinds) == 0;
        kinds |= part.kinds;
    }

    if (!isValid) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto added = parts_.TryAppend(args.parts); !added) {
        return added;
    }

    beginGroup_ = Move(args.beginGroup);
    endGroup_ = Move(args.endGroup);
    removeItems_ = Move(args.removeItems);
    return Result<void>::Success();
}

AnimationTimelineRowStack::Place AnimationTimelineRowStack::PlaceOf(usize lane) const noexcept {
    for (const Part& part : parts_) {
        const usize count = part.source->LaneCount();
        if (lane < count) {
            return {part.source, lane};
        }

        lane -= count;
    }

    return {};
}

AnimationTimelineRowStack::Place
AnimationTimelineRowStack::SourceOf(ui::TrackItemId id) const noexcept {
    const uint32 kind = AnimationTimelineKinds(KindOfTrackItem(id));
    usize first = 0;
    for (const Part& part : parts_) {
        if ((part.kinds & kind) != 0) {
            return {part.source, first};
        }

        first += part.source->LaneCount();
    }

    return {};
}

// ---- 줄 ----

uint64 AnimationTimelineRowStack::Revision() noexcept {
    // 저마다 커지기만 하므로 어느 하나가 바뀌면 합도 커진다.
    uint64 revision = 0;
    for (const Part& part : parts_) {
        revision += part.source->Revision();
    }

    return revision;
}

usize AnimationTimelineRowStack::LaneCount() const noexcept {
    usize count = 0;
    for (const Part& part : parts_) {
        count += part.source->LaneCount();
    }

    return count;
}

ui::TrackLane AnimationTimelineRowStack::LaneAt(usize lane) const noexcept {
    const Place place = PlaceOf(lane);
    return place.source != nullptr ? place.source->LaneAt(place.lane) : ui::TrackLane{};
}

AnimationTimelineRow AnimationTimelineRowStack::RowAt(usize lane) const noexcept {
    const Place place = PlaceOf(lane);
    return place.source != nullptr ? place.source->RowAt(place.lane) : AnimationTimelineRow{};
}

void AnimationTimelineRowStack::SetCollapsed(usize lane, bool collapsed) noexcept {
    if (const Place place = PlaceOf(lane); place.source != nullptr) {
        place.source->SetCollapsed(place.lane, collapsed);
    }
}

void AnimationTimelineRowStack::ShowAllRows() noexcept {
    filter_.Clear();
    for (const Part& part : parts_) {
        part.source->ShowAllRows();
    }
}

Result<void> AnimationTimelineRowStack::SetFilter(StringView text) noexcept {
    String next(allocator_);
    if (auto assigned = next.TryAssign(text); !assigned) {
        return assigned;
    }

    for (usize index = 0; index < parts_.Size(); ++index) {
        auto set = parts_[index].source->SetFilter(text);
        if (!set) {
            // 앞의 소스도 앞의 글로 되돌린다. 그것마저 되지 않으면 다음 글이 맞춘다.
            for (usize before = 0; before < index; ++before) {
                (void)parts_[before].source->SetFilter(filter_.View());
            }

            return set;
        }
    }

    filter_ = Move(next);
    return Result<void>::Success();
}

Result<void> AnimationTimelineRowStack::FillRowMenu(usize lane, ui::MenuBuilder& menu) noexcept {
    const Place place = PlaceOf(lane);
    return place.source != nullptr ? place.source->FillRowMenu(place.lane, menu)
                                   : Result<void>::Success();
}

Text AnimationTimelineRowStack::RenameProblem(ui::TrackItemId row, StringView name) const noexcept {
    const Place place = SourceOf(row);
    return place.source != nullptr ? place.source->RenameProblem(row, name) : Text();
}

void AnimationTimelineRowStack::RenameRow(ui::TrackItemId row, StringView name) noexcept {
    if (const Place place = SourceOf(row); place.source != nullptr) {
        place.source->RenameRow(row, name);
    }
}

// ---- 항목 ----

Result<void> AnimationTimelineRowStack::ReadItems(usize lane, const Interval<double>& time,
                                                  Array<ui::TrackItem>& out) noexcept {
    const Place place = PlaceOf(lane);
    return place.source != nullptr ? place.source->ReadItems(place.lane, time, out)
                                   : Result<void>::Success();
}

Result<usize> AnimationTimelineRowStack::FindItem(ui::TrackItemId id, ui::TrackItem& out) noexcept {
    const Place place = SourceOf(id);
    if (place.source == nullptr) {
        return Result<usize>::Failure(ErrorCode::NotFound);
    }

    const auto lane = place.source->FindItem(id, out);
    return lane ? Result<usize>::Success(place.lane + lane.Value())
                : Result<usize>::Failure(lane.Error());
}

bool AnimationTimelineRowStack::CanMove(ui::TrackItemId pressed, ui::TrackItemId item,
                                        ui::TrackItemPart part) noexcept {
    AnimationTimelineRowSource* const source = SourceOf(item).source;
    const bool isTogether = pressed == ui::TrackItemId::None || SourceOf(pressed).source == source;
    return source != nullptr && isTogether && source->CanMove(pressed, item, part);
}

bool AnimationTimelineRowStack::CanMoveToLane(ui::TrackItemId item, usize lane) noexcept {
    const Place place = PlaceOf(lane);
    return place.source != nullptr && SourceOf(item).source == place.source &&
           place.source->CanMoveToLane(item, place.lane);
}

Result<void> AnimationTimelineRowStack::ReadSnapTimes(ui::TrackItemId pressed,
                                                      Array<ui::TrackSnapTime>& out) noexcept {
    auto done = Result<void>::Success();
    for (const Part& part : parts_) {
        done = done ? part.source->ReadSnapTimes(pressed, out) : Move(done);
    }

    return done;
}

void AnimationTimelineRowStack::KeepRequired(Array<ui::TrackItemId>& items) noexcept {
    for (const Part& part : parts_) {
        part.source->KeepRequired(items);
    }
}

Text AnimationTimelineRowStack::LaneCaption(usize lane) const noexcept {
    const Place place = PlaceOf(lane);
    return place.source != nullptr ? place.source->LaneCaption(place.lane) : Text();
}

Result<void> AnimationTimelineRowStack::PaintLane(usize lane, ui::PaintList& list,
                                                  const ui::Geometry& area,
                                                  const Interval<double>& time,
                                                  int32 layer) noexcept {
    const Place place = PlaceOf(lane);
    return place.source != nullptr ? place.source->PaintLane(place.lane, list, area, time, layer)
                                   : Result<void>::Success();
}

// ---- 편집 ----

void AnimationTimelineRowStack::BeginEdit(const Text& label) noexcept {
    // 되돌리기의 이름은 옮긴 것의 종류와 수로 소스가 정한다.
    (void)label;
    // 다른 화면이 연 묶음이면 끼어들지 않는다. 그동안의 쓰기는 모두 거절한다.
    isOpen_ = beginGroup_.IsBound() && beginGroup_.Execute();
    for (usize index = 0; isOpen_ && index < parts_.Size(); ++index) {
        parts_[index].source->SetEditing(true);
    }
}

void AnimationTimelineRowStack::EndEdit(bool applied) noexcept {
    if (isOpen_) {
        isOpen_ = false;
        endGroup_.Execute(applied);
    }

    // 열지 못한 끌기도 소스에는 누른 항목이 남아 있다.
    for (const Part& part : parts_) {
        part.source->SetEditing(false);
    }
}

void AnimationTimelineRowStack::SetEditing(bool isEditing) noexcept {
    (void)isEditing;
}

Result<void> AnimationTimelineRowStack::MoveItems(Span<const ui::TrackItemPlace> places,
                                                  ui::EditChange change) noexcept {
    if (!isOpen_) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (places.IsEmpty()) {
        return Result<void>::Success();
    }

    const Place owner = SourceOf(places[0].id);
    Array<ui::TrackItemPlace> own(allocator_);
    for (const ui::TrackItemPlace& place : places) {
        const Place to = PlaceOf(place.lane);
        if (owner.source == nullptr || SourceOf(place.id).source != owner.source) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        if (to.source != owner.source) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        ui::TrackItemPlace moved = place;
        moved.lane = to.lane;
        if (auto added = own.TryPushBack(moved); !added) {
            return added;
        }
    }

    return owner.source->MoveItems(own.View(), change);
}

Result<void> AnimationTimelineRowStack::RemoveItems(Span<const ui::TrackItemId> items) noexcept {
    return isOpen_ ? removeItems_.Execute(items) : Result<void>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks::editor
