#include "AnimationTimelineRowList.h"

#include "../EditorAnimationLog.h"
#include "AnimationTimelineRowCell.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Text.h>
#include <ToolElements/Editing/ElementInput.h>
#include <ToolElements/Time/TrackLaneView.h>
#include <UiCore/InputMetrics.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::editor {

AnimationTimelineRowList::AnimationTimelineRowList(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator), tops_(allocator), cells_(allocator) {
    SetClipToBounds(true);
}

AnimationTimelineRowList::~AnimationTimelineRowList() noexcept {
    Release();
}

Result<void> AnimationTimelineRowList::Initialize(Args&& args) noexcept {
    if (contextMenu_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.source == nullptr || !args.lanes || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto anchor = ui::MenuAnchor::MakeContextAnchor(allocator_);
    if (!anchor) {
        return Result<void>::Failure(anchor.Error());
    }

    if (auto added = TryAddChild(anchor.Value()); !added) {
        return added;
    }

    args_ = Move(args);
    contextMenu_ = Move(anchor.Value());
    contextMenu_->SetMenuFactory(ui::MenuAnchor::MenuFactory::CreateLambda(
        [this]() noexcept { return MakeRowMenu(contextLane_, *contextMenu_); }));
    return Result<void>::Success();
}

void AnimationTimelineRowList::Release() noexcept {
    if (contextMenu_) {
        contextMenu_->DisconnectMenu();
    }

    RemoveCells(0);
    tops_.Clear();
    PressTrack(ui::TrackItemId::None);
    args_ = {};
}

void AnimationTimelineRowList::RemoveCells(usize count) noexcept {
    while (cells_.Size() > count) {
        const SharedPtr<AnimationTimelineRowCell> cell = cells_.Last();
        cell->Detach();
        (void)RemoveChild(*cell);
        (void)cells_.TryPopBack();
    }
}

Result<void> AnimationTimelineRowList::AddCell() noexcept {
    auto made =
        SharedPtr<AnimationTimelineRowCell>::TryMake(allocator_, allocator_, *this, args_.shaper);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    auto added = made.Value()->Initialize();
    if (added) {
        added = cells_.TryPushBack(made.Value());
    }

    if (!added) {
        return added;
    }

    added = TryAddChild(made.Value());
    if (!added) {
        (void)cells_.TryRemoveAt(cells_.Size() - 1);
    }

    return added;
}

Result<void> AnimationTimelineRowList::ReadTops() noexcept {
    tops_.Clear();
    double top = 0.0;
    auto done = tops_.TryPushBack(top);
    const usize count = args_.source->LaneCount();
    for (usize lane = 0; done && lane < count; ++lane) {
        top += static_cast<double>(args_.source->LaneAt(lane).height);
        done = tops_.TryPushBack(top);
    }

    return done;
}

Result<void> AnimationTimelineRowList::KeepRenamedCell(usize first, usize count) noexcept {
    usize from = 0;
    while (from < cells_.Size() && !cells_[from]->IsRenaming()) {
        ++from;
    }

    if (from == cells_.Size()) {
        return Result<void>::Success();
    }

    const ui::TrackItemId row = cells_[from]->Row().id;
    usize to = 0;
    while (to < count && args_.source->RowAt(first + to).id != row) {
        ++to;
    }

    if (to == count) {
        cells_[from]->CancelRename();
        return Result<void>::Success();
    }

    auto done = Result<void>::Success();
    while (done && cells_.Size() <= to) {
        done = AddCell();
    }

    if (done && from != to) {
        SharedPtr<AnimationTimelineRowCell> moved = Move(cells_[from]);
        cells_[from] = Move(cells_[to]);
        cells_[to] = Move(moved);
    }

    return done;
}

Result<void> AnimationTimelineRowList::ShowRows(usize first, usize count, bool rebind) noexcept {
    auto done = KeepRenamedCell(first, count);
    RemoveCells(count);
    for (usize index = 0; done && index < count; ++index) {
        if (index >= cells_.Size()) {
            done = AddCell();
        }

        const usize lane = first + index;
        if (done && (rebind || !cells_[index]->IsBound() || cells_[index]->Lane() != lane)) {
            done = cells_[index]->Bind(lane, args_.source->RowAt(lane));
        }
    }

    firstLane_ = first;
    InvalidateArrangement();
    return done;
}

void AnimationTimelineRowList::Update() noexcept {
    if (args_.source == nullptr) {
        return;
    }

    // 트랙이 먼저 읽는다. 줄이 줄어 넘긴 거리가 잘린 것도 바로 보인다.
    args_.lanes->Refresh();
    const uint64 revision = args_.source->Revision();
    const double offset = args_.lanes->ScrollOffset();
    const float height = GetGeometry().size.y;
    const bool isRead = !tops_.IsEmpty() && revision == revision_;
    if (isRead && offset == offset_ && height == height_) {
        return;
    }

    revision_ = revision;
    offset_ = offset;
    height_ = height;
    auto shown = isRead ? Result<void>::Success() : ReadTops();
    if (shown) {
        const usize laneCount = tops_.Size() - 1;
        usize first = 0;
        while (first < laneCount && tops_[first + 1] <= offset) {
            ++first;
        }

        usize last = first;
        while (last < laneCount && tops_[last] < offset + static_cast<double>(height)) {
            ++last;
        }

        shown = ShowRows(first, last - first, !isRead);
    }

    if (!shown) {
        Log::Warning(LogEditorAnimation, "The timeline row names could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

void AnimationTimelineRowList::SetCollapsed(usize lane, bool collapsed) noexcept {
    if (args_.source != nullptr) {
        args_.source->SetCollapsed(lane, collapsed);
    }
}

void AnimationTimelineRowList::PressRow(ui::TrackItemId row, uint32 user) noexcept {
    pressedRow_ = row;
    lastRow_ = row;
    if (args_.lanes) {
        ui::TakePointerFocus(*args_.lanes, user);
    }
}

Text AnimationTimelineRowList::RenameProblem(ui::TrackItemId row, StringView name) const noexcept {
    return args_.source != nullptr ? args_.source->RenameProblem(row, name) : Text();
}

void AnimationTimelineRowList::RenameRow(ui::TrackItemId row, StringView name) noexcept {
    if (args_.source != nullptr) {
        args_.source->RenameRow(row, name);
    }
}

Result<SharedPtr<ui::Element>>
AnimationTimelineRowList::MakeRowMenu(usize lane, ui::MenuAnchor& anchor) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    if (args_.source == nullptr) {
        return Made::Failure(ErrorCode::NotReady);
    }

    auto context = ui::MenuContext::ForElement(allocator_, anchor, args_.shaper, anchor);
    if (!context) {
        return Made::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), &anchor);
    if (auto filled = args_.source->FillRowMenu(lane, menu); !filled) {
        return Made::Failure(filled.Error());
    }

    auto panel = menu.MakePanel();
    return panel ? Made::Success(SharedPtr<ui::Element>(panel.Value()))
                 : Made::Failure(panel.Error());
}

void AnimationTimelineRowList::OpenRowMenu(usize lane, const ui::PointerEvent& event) noexcept {
    const Optional<Vec2> local = ui::LocalPoint(*this, event.position);
    if (!local || !contextMenu_) {
        return;
    }

    contextLane_ = lane;
    if (auto opened = contextMenu_->OpenAt(*local, event.userId, ui::FocusCause::Pointer);
        !opened) {
        Log::Warning(LogEditorAnimation, "The timeline row menu could not be opened: {Error}",
                     ErrorCodeName(opened.Error()));
    }
}

AnimationTimelineRowCell* AnimationTimelineRowList::FindCell(usize lane) const noexcept {
    return lane >= firstLane_ && lane - firstLane_ < cells_.Size() ? cells_[lane - firstLane_].Get()
                                                                   : nullptr;
}

Vec2 AnimationTimelineRowList::ComputeDesiredSize(float) const noexcept {
    return {};
}

Result<void> AnimationTimelineRowList::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!contextMenu_) {
        return Result<void>::Success();
    }

    // 높이가 바뀌면 보이는 줄이 달라진다.
    if (geometry.size.y != height_) {
        Update();
    }

    auto placed = contextMenu_->ArrangeIfNeeded(geometry.MakeChild({}, {1, 0, 0, 1, 0, 0}, {}, {}));
    for (usize index = 0; placed && index < cells_.Size(); ++index) {
        const usize lane = cells_[index]->Lane();
        if (lane + 1 >= tops_.Size()) {
            continue;
        }

        const float top = static_cast<float>(tops_[lane] - offset_);
        const float height = static_cast<float>(tops_[lane + 1] - tops_[lane]);
        placed = cells_[index]->ArrangeIfNeeded(
            geometry.MakeChild({geometry.size.x, height}, {1, 0, 0, 1, 0, top}, {}, {}));
    }

    return placed;
}

ui::PointerReply AnimationTimelineRowList::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    if (event.type == ui::PointerEventType::Wheel && args_.lanes) {
        // 끄는 동안 화면이 밀리면 누른 자리가 어긋난다.
        if (args_.lanes->IsDragging()) {
            return {.handled = true};
        }

        const double before = args_.lanes->ScrollOffset();
        args_.lanes->SetScrollOffset(before -
                                     static_cast<double>(event.wheel * ui::WheelScrollStep));
        if (args_.lanes->ScrollOffset() != before) {
            Update();
            return {.handled = true};
        }
    }

    return Element::OnPointerEvent(event);
}

} // namespace rocks::editor
