#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationEventDetails.h"

#include "../Details/AnimationCells.h"
#include "../Details/NameChoice.h"
#include "AnimationEventDuration.h"
#include "AnimationEventEditing.h"
#include "AnimationEventLabel.h"

#include <Animation/AnimationClip.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>

// 행의 구성이다. 칸은 AnimationEventDetailsCells.cpp에 있다.
namespace rocks::editor {

namespace animation_event_details {

using ElementResult = Result<SharedPtr<ui::Element>>;
using Field = AnimationEventDetails::Field;

constexpr TextLiteral OneEventText = Loc("AnimationEvents.Details.Event", "Event: {Name}");
constexpr TextLiteral EventsText =
    Loc("AnimationEvents.Details.Events", "{Count, plural, one {# Event} other {# Events}}",
        {.note = "Header of the details of the selected animation events."});
constexpr TextLiteral TriggerText =
    Loc("AnimationEvents.Details.Trigger", "Trigger",
        {.note = "Properties that decide when an animation event fires."});
constexpr TextLiteral LinkText =
    Loc("AnimationEvents.Details.Link", "Link",
        {.note = "Properties that decide how an event follows the segment under it."});
constexpr TextLiteral IssueText = Loc("AnimationEvents.Details.Issue", "Issue");
constexpr TextLiteral SettingsText = Loc("AnimationEvents.Details.Settings", "Settings");

bool IsSame(Span<const uint32> left, Span<const uint32> right) noexcept {
    bool isSame = left.Size() == right.Size();
    for (usize index = 0; isSame && index < left.Size(); ++index) {
        isSame = left[index] == right[index];
    }

    return isSame;
}

bool IsSame(Span<const Name> left, Span<const Name> right) noexcept {
    bool isSame = left.Size() == right.Size();
    for (usize index = 0; isSame && index < left.Size(); ++index) {
        isSame = left[index] == right[index];
    }

    return isSame;
}

} // namespace animation_event_details

bool AnimationEventDetails::Shape::operator==(const Shape& other) const noexcept {
    return events.Get() == other.events.Get() &&
           animation_event_details::IsSame(slots.View(), other.slots.View()) &&
           label.IsIdentical(other.label) && index == other.index && hasIssue == other.hasIssue &&
           areRanged == other.areRanged;
}

AnimationEventDetails::AnimationEventDetails(Allocator& allocator) noexcept
    : allocator_(allocator), shape_(allocator) {
}

AnimationEventDetails::~AnimationEventDetails() noexcept = default;

Result<void> AnimationEventDetails::Start(const StartArgs& args) noexcept {
    if (args.editing == nullptr || args.commands == nullptr || args.cells == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = args;
    return Result<void>::Success();
}

void AnimationEventDetails::Release() noexcept {
    args_ = {};
}

Result<bool> AnimationEventDetails::SetEvents(Span<const uint32> numbers) noexcept {
    if (events_ ? animation_event_details::IsSame(events_->View(), numbers) : numbers.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    auto made = SharedPtr<Numbers>::TryMake(allocator_, allocator_);
    auto added = made ? made.Value()->TryAppend(numbers) : Result<void>::Failure(made.Error());
    if (!added) {
        return Result<bool>::Failure(added.Error());
    }

    made.Value()->Sort();
    if (events_ && animation_event_details::IsSame(events_->View(), made.Value()->View())) {
        return Result<bool>::Success(false);
    }

    events_ = made.Value();
    return Result<bool>::Success(true);
}

bool AnimationEventDetails::HasEvents() const noexcept {
    return events_ && !events_->IsEmpty();
}

// ---- 구성 ----

Result<void> AnimationEventDetails::ReadShape(Shape& out) const noexcept {
    if (args_.editing == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    out.events = events_;
    if (!HasEvents()) {
        return Result<void>::Success();
    }

    const AnimationEventEditing& editing = *args_.editing;
    if (auto read = editing.ReadLinkSlots(out.slots); !read) {
        return read;
    }

    out.areRanged = true;
    for (const uint32 number : *events_) {
        const Optional<uint32> at = editing.FindEvent(number);
        if (!at) {
            continue;
        }

        const ClipEvent& event = editing.Draft().Events()[*at];
        out.hasIssue = out.hasIssue || !editing.IssueText(*at).IsEmpty();
        out.areRanged = out.areRanged && HasAnimationEventDuration(event);
        if (events_->Size() == 1) {
            out.label = AnimationEventLabel(editing, *at);
            out.index = editing.FindStoredEvent(number);
        }

        // 없는 슬롯의 이름도 보여야 무엇이 잘못인지 알 수 있다.
        if (editing.UsesLinks() && !PlaceOfName(event.linkSlot, out.slots.View())) {
            if (auto added = out.slots.TryPushBack(event.linkSlot); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

bool AnimationEventDetails::NeedsRebuild() const noexcept {
    Shape shape(allocator_);
    return ReadShape(shape) && !(shape == shape_);
}

Text AnimationEventDetails::Title() const noexcept {
    using namespace animation_event_details;
    const usize count = shape_.events->Size();
    return count == 1 ? OneEventText.Format({{"Name", shape_.label.Clone()}})
                      : EventsText.Format({{"Count", static_cast<int64>(count)}});
}

Result<void> AnimationEventDetails::AddRows(InspectorLayoutBuilder& layout) noexcept {
    using namespace animation_event_details;
    Shape shape(allocator_);
    if (auto read = ReadShape(shape); !read) {
        return read;
    }

    shape_ = Move(shape);
    rowUi_ = layout.RowUi();
    if (!HasEvents()) {
        return Result<void>::Success();
    }

    auto done = AddEventRows(layout);
    done = done ? layout.EditCategory(TriggerCategory, InspectorCategoryPriority::TypeSpecific,
                                      Text(TriggerText))
                : Move(done);
    for (const Field field : {Field::Chance, Field::OnDedicatedServer, Field::OnFollower,
                              Field::FilterType, Field::FilterLod}) {
        done = done ? layout.AddCustomRow(TriggerCategory, MakeRow(field)) : Move(done);
    }

    if (!done || !args_.editing->UsesLinks()) {
        return done;
    }

    done =
        layout.EditCategory(LinkCategory, InspectorCategoryPriority::TypeSpecific, Text(LinkText));
    for (const Field field : {Field::LinkMethod, Field::LinkSlot, Field::Immediate}) {
        done = done ? layout.AddCustomRow(LinkCategory, MakeRow(field)) : Move(done);
    }

    return done;
}

Result<void> AnimationEventDetails::AddEventRows(InspectorLayoutBuilder& layout) noexcept {
    using namespace animation_event_details;
    auto done =
        layout.EditCategory(EventCategory, InspectorCategoryPriority::TypeSpecific, Title());
    if (done && shape_.hasIssue) {
        InspectorCustomRow issue;
        issue.tag = "Issue";
        issue.name = Text(animation_event_details::IssueText);
        issue.filterText = Text(animation_event_details::IssueText);
        issue.makeWholeRow = InspectorRowFactory::CreateLambda(
            [weak = WeakFromThis()](Allocator& allocator) noexcept {
                const SharedPtr<AnimationEventDetails> self = weak.Lock();
                return self ? self->MakeIssueCell(allocator)
                            : ElementResult::Failure(ErrorCode::NotReady);
            });
        done = layout.AddCustomRow(EventCategory, Move(issue));
    }

    for (const bool isType : {false, true}) {
        done = done ? layout.AddCustomRow(EventCategory, MakeNameRow(isType)) : Move(done);
    }

    for (const Field field : {Field::Time, Field::Duration, Field::WeightThreshold}) {
        if (field != Field::Duration || shape_.areRanged) {
            done = done ? layout.AddCustomRow(EventCategory, MakeRow(field)) : Move(done);
        }
    }

    return done ? AddSettingsRow(layout) : Move(done);
}

Result<void> AnimationEventDetails::AddSettingsRow(InspectorLayoutBuilder& layout) noexcept {
    using namespace animation_event_details;
    InspectorCustomRow row;
    row.tag = "Settings";
    row.name = Text(SettingsText);
    row.filterText = Text(SettingsText);
    if (shape_.events->Size() > 1) {
        row.makeValue = InspectorRowFactory::CreateLambda(
            [weak = WeakFromThis()](Allocator& allocator) noexcept {
                const SharedPtr<AnimationEventDetails> self = weak.Lock();
                return self ? self->MakeManySettingsCell(allocator)
                            : ElementResult::Failure(ErrorCode::NotReady);
            });
        return layout.AddCustomRow(EventCategory, Move(row));
    }

    if (!shape_.index) {
        // 없어진 이벤트다. 곧 다른 것을 고른다.
        return Result<void>::Success();
    }

    StringBuilder<> path(allocator_);
    if (auto written = path.TryAppendFormat("events[{}].settings", *shape_.index); !written) {
        return written;
    }

    // 기록이 경로를 복사한다.
    row.field = path.View();
    return layout.AddCustomRow(EventCategory, Move(row));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
