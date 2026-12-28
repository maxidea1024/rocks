#include "AnimationCompositionItemDetails.h"

#include "../Details/AnimationCells.h"
#include "../Details/NameChoice.h"
#include "../Events/AnimationEventDetails.h"
#include "AnimationCompositionEdits.h"
#include "AnimationCompositionIssueTexts.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>

namespace rocks::editor {

namespace animation_composition_item_details {

using ElementResult = Result<SharedPtr<ui::Element>>;

constexpr StringView SectionCategory = "Composition Section";
constexpr StringView SegmentCategory = "Composition Segment";

constexpr TextLiteral OneSectionText =
    Loc("AnimationCompositionEditor.Details.Section", "Section: {Name}");
constexpr TextLiteral SectionsText =
    Loc("AnimationCompositionEditor.Details.Sections",
        "{Count, plural, one {# Section} other {# Sections}}",
        {.note = "Header of the details of the selected composition sections."});
constexpr TextLiteral OneSegmentText =
    Loc("AnimationCompositionEditor.Details.Segment", "Segment: {Name}");
constexpr TextLiteral SegmentsText =
    Loc("AnimationCompositionEditor.Details.Segments",
        "{Count, plural, one {# Segment} other {# Segments}}",
        {.note = "Header of the details of the selected animation segments."});
constexpr TextLiteral NoAnimationText =
    Loc("AnimationCompositionEditor.Details.NoAnimation", "No Animation");

constexpr TextLiteral IssueRowText = Loc("AnimationCompositionEditor.Details.Issue", "Issue");
constexpr TextLiteral NameText = Loc("AnimationCompositionEditor.Details.Name", "Name");
constexpr TextLiteral NameToolTip =
    Loc("AnimationCompositionEditor.Details.NameToolTip",
        "The name that game code uses to jump to this section. Renaming a section also renames the "
        "links to it in this composition.");
constexpr TextLiteral AnimationText =
    Loc("AnimationCompositionEditor.Details.Animation", "Animation");
constexpr TextLiteral ResetLengthText =
    Loc("AnimationCompositionEditor.Details.SyncLength", "Sync with Animation Length");

ElementResult NotReady() noexcept {
    return ElementResult::Failure(ErrorCode::NotReady);
}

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

// names에 없는 이름이면 끝에 더한다.
Result<void> AddMissingName(Name name, Array<Name>& names) noexcept {
    return PlaceOfName(name, names.View()) ? Result<void>::Success() : names.TryPushBack(name);
}

} // namespace animation_composition_item_details

bool AnimationCompositionItemDetails::Shape::operator==(const Shape& other) const noexcept {
    using namespace animation_composition_item_details;
    return items.Get() == other.items.Get() && IsSame(sections.View(), other.sections.View()) &&
           IsSame(slots.View(), other.slots.View()) && sectionName == other.sectionName &&
           segmentClip == other.segmentClip && segmentName.IsIdentical(other.segmentName) &&
           hasSectionIssue == other.hasSectionIssue && hasSegmentIssue == other.hasSegmentIssue &&
           hasLongSegment == other.hasLongSegment;
}

AnimationCompositionItemDetails::AnimationCompositionItemDetails(Allocator& allocator) noexcept
    : allocator_(allocator), shape_(allocator) {
}

AnimationCompositionItemDetails::~AnimationCompositionItemDetails() noexcept = default;

Result<void> AnimationCompositionItemDetails::Start(StartArgs&& args) noexcept {
    if (args.edits == nullptr || args.cells == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto events = SharedPtr<AnimationEventDetails>::TryMake(allocator_, allocator_);
    auto started = events ? events.Value()->Start({.editing = args.eventEditing,
                                                   .commands = args.eventCommands,
                                                   .cells = args.cells})
                          : Result<void>::Failure(events.Error());
    if (!started) {
        return started;
    }

    events_ = Move(events.Value());
    args_ = Move(args);
    layouts_[0] = {.type = ObjectTypeIdOf<AnimationComposition>(),
                   .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
                       this, &AnimationCompositionItemDetails::Customize)};
    return Result<void>::Success();
}

void AnimationCompositionItemDetails::Release() noexcept {
    // 이 처리기들 안에서 창을 닫을 수 있다. 실행 중인 것은 비울 수만 있다.
    args_.renameSection.Unbind();
    args_.setSectionTime.Unbind();
    args_.replaceClip.Unbind();
    args_.couldReplace.Unbind();
    args_.edits = nullptr;
    args_.cells = nullptr;
    args_.eventEditing = nullptr;
    args_.eventCommands = nullptr;
    if (events_) {
        events_->Release();
    }

    refresh_ = {};
}

bool AnimationCompositionItemDetails::CanEdit() const noexcept {
    return args_.edits != nullptr && args_.edits->CanEdit();
}

// ---- 고른 것 ----

Result<bool> AnimationCompositionItemDetails::SetItems(Span<const ui::TrackItemId> items) noexcept {
    using namespace animation_composition_item_details;
    if (!events_) {
        return Result<bool>::Failure(ErrorCode::NotReady);
    }

    auto made = SharedPtr<Items>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<bool>::Failure(made.Error());
    }

    Items& next = *made.Value();
    Array<uint32> events(allocator_);
    for (const ui::TrackItemId id : items) {
        const AnimationTimelineItemKind kind = KindOfTrackItem(id);
        Array<uint32>* const target = kind == AnimationTimelineItemKind::Section   ? &next.sections
                                      : kind == AnimationTimelineItemKind::Segment ? &next.segments
                                      : kind == AnimationTimelineItemKind::Event   ? &events
                                                                                   : nullptr;
        if (target == nullptr) {
            continue;
        }

        if (auto added = target->TryPushBack(NumberOfTrackItem(id)); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    // 실패하면 앞의 것이 모두 남는다. 아래의 일은 실패하지 않는다.
    const auto areEventsChanged = events_->SetEvents(events.View());
    if (!areEventsChanged) {
        return Result<bool>::Failure(areEventsChanged.Error());
    }

    next.sections.Sort();
    next.segments.Sort();
    if (items_ && IsSame(items_->sections.View(), next.sections.View()) &&
        IsSame(items_->segments.View(), next.segments.View())) {
        return Result<bool>::Success(areEventsChanged.Value());
    }

    items_ = made.Value();
    return Result<bool>::Success(true);
}

bool AnimationCompositionItemDetails::HasItems() const noexcept {
    return items_ &&
           (!items_->sections.IsEmpty() || !items_->segments.IsEmpty() || events_->HasEvents());
}

bool AnimationCompositionItemDetails::IsFirstSection(const Items& items) const noexcept {
    if (args_.edits == nullptr || items.sections.Size() != 1) {
        return false;
    }

    const auto at = args_.edits->FindSection(items.sections[0]);
    return at && *at == args_.edits->Draft().FirstSection();
}

// ---- 구성 ----

Result<void> AnimationCompositionItemDetails::ReadShape(Shape& out) const noexcept {
    using namespace animation_composition_item_details;
    if (args_.edits == nullptr || !items_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const AnimationCompositionEdits& edits = *args_.edits;
    const AnimationCompositionDraft& draft = edits.Draft();
    out.items = items_;
    if (!items_->sections.IsEmpty()) {
        for (const AnimationCompositionSection& section : draft.Sections()) {
            if (auto added = out.sections.TryPushBack(section.name); !added) {
                return added;
            }
        }

        for (uint32 track = 0; track < draft.TrackCount(); ++track) {
            if (auto added = out.slots.TryPushBack(draft.TrackSlot(track)); !added) {
                return added;
            }
        }
    }

    for (const uint32 number : items_->sections) {
        const auto at = edits.FindSection(number);
        out.hasSectionIssue = out.hasSectionIssue || (at && edits.FindSectionIssue(*at) != nullptr);
        if (!at) {
            continue;
        }

        const AnimationCompositionSection& section = draft.Sections()[*at];
        if (items_->sections.Size() == 1) {
            out.sectionName = section.name;
        }

        auto added = AddMissingName(section.nextSection, out.sections);
        added = added ? AddMissingName(section.linkSlot, out.slots) : Move(added);
        if (!added) {
            return added;
        }
    }

    for (const uint32 number : items_->segments) {
        const auto at = edits.FindSegment(number);
        if (!at) {
            continue;
        }

        out.hasSegmentIssue =
            out.hasSegmentIssue || edits.FindSegmentIssue(at->track, at->segment) != nullptr;
        out.hasLongSegment = out.hasLongSegment || edits.SegmentState(at->track, at->segment) ==
                                                       AnimationCompositionSegmentState::TooLong;
        if (items_->segments.Size() == 1) {
            out.segmentClip = edits.SegmentClip(at->track, at->segment);
            out.segmentName = edits.SegmentName(at->track, at->segment);
        }
    }

    return Result<void>::Success();
}

void AnimationCompositionItemDetails::Refresh() noexcept {
    // 끄는 동안에는 순서가 바뀌어도 다시 짓지 않는다. 놓은 뒤에 맞춘다.
    if (args_.edits == nullptr || args_.edits->IsEditing() || !HasItems()) {
        return;
    }

    Shape shape(allocator_);
    // 읽지 못하면 다음에 다시 본다.
    if ((ReadShape(shape) && !(shape == shape_)) || events_->NeedsRebuild()) {
        refresh_.Request();
    }
}

Result<void> AnimationCompositionItemDetails::HideFields(InspectorLayoutBuilder& layout) noexcept {
    const TypeSchema* const schemas[] = {&GeneratedType<AnimationComposition>::Schema(),
                                         &GeneratedType<AnimationAsset>::Schema()};
    for (const TypeSchema* const schema : schemas) {
        for (const FieldSchema& field : schema->fields) {
            if (auto hidden = layout.HideField(StringView(field.name.Data(), field.name.Size()));
                !hidden) {
                return hidden;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationCompositionItemDetails::Customize(InspectorLayoutBuilder& layout) noexcept {
    using namespace animation_composition_item_details;
    if (args_.edits == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto hidden = HideFields(layout); !hidden || !HasItems()) {
        return hidden;
    }

    // 문서 알림이 창의 프레임보다 먼저 온다. 옛 값으로 짓지 않게 다시 읽는다.
    (void)args_.edits->Revision();
    Shape shape(allocator_);
    if (auto read = ReadShape(shape); !read) {
        return read;
    }

    shape_ = Move(shape);
    rowUi_ = layout.RowUi();
    refresh_ = layout.RefreshRequest();
    const StringView order[] = {
        SectionCategory, SegmentCategory, AnimationEventDetails::EventCategory,
        AnimationEventDetails::TriggerCategory, AnimationEventDetails::LinkCategory};
    auto done = layout.SortCategories(order);
    done = done && !items_->sections.IsEmpty() ? AddSectionRows(layout) : Move(done);
    done = done && !items_->segments.IsEmpty() ? AddSegmentRows(layout) : Move(done);
    return done ? events_->AddRows(layout) : Move(done);
}

Text AnimationCompositionItemDetails::SectionTitle() const noexcept {
    using namespace animation_composition_item_details;
    const usize count = shape_.items->sections.Size();
    return count == 1 ? OneSectionText.Format({{"Name", args_.edits->NameText(shape_.sectionName)}})
                      : SectionsText.Format({{"Count", static_cast<int64>(count)}});
}

Text AnimationCompositionItemDetails::SegmentTitle() const noexcept {
    using namespace animation_composition_item_details;
    const Array<uint32>& segments = shape_.items->segments;
    if (segments.Size() != 1) {
        return SegmentsText.Format({{"Count", static_cast<int64>(segments.Size())}});
    }

    const auto at = args_.edits->FindSegment(segments[0]);
    Text name = at ? args_.edits->SegmentName(at->track, at->segment) : Text();
    return OneSegmentText.Format({{"Name", name.IsEmpty() ? Text(NoAnimationText) : Move(name)}});
}

Text AnimationCompositionItemDetails::IssueText(const Items& items, bool isSection) const noexcept {
    if (args_.edits == nullptr) {
        return Text();
    }

    const AnimationCompositionEdits& edits = *args_.edits;
    for (const uint32 number : isSection ? items.sections.View() : items.segments.View()) {
        const AnimationCompositionDiagnostic* issue = nullptr;
        if (isSection) {
            const auto at = edits.FindSection(number);
            issue = at ? edits.FindSectionIssue(*at) : nullptr;
        } else {
            const auto at = edits.FindSegment(number);
            issue = at ? edits.FindSegmentIssue(at->track, at->segment) : nullptr;
        }

        if (issue != nullptr) {
            return AnimationCompositionIssueText(*issue);
        }
    }

    return Text();
}

Result<SharedPtr<ui::Element>>
AnimationCompositionItemDetails::MakeIssueCell(bool isSection, Allocator& allocator) noexcept {
    using namespace animation_composition_item_details;
    if (args_.cells == nullptr) {
        return NotReady();
    }

    return args_.cells->MakeIssue(
        allocator, rowUi_,
        Delegate<Text()>::CreateLambda(
            [weak = WeakFromThis(), items = shape_.items, isSection]() noexcept {
                const SharedPtr<AnimationCompositionItemDetails> self = weak.Lock();
                return self ? self->IssueText(*items, isSection) : Text();
            }));
}

Result<void> AnimationCompositionItemDetails::AddIssueRow(InspectorLayoutBuilder& layout,
                                                          bool isSection) noexcept {
    using namespace animation_composition_item_details;
    InspectorCustomRow row;
    row.tag = "Issue";
    row.name = Text(IssueRowText);
    row.filterText = Text(IssueRowText);
    row.makeWholeRow = InspectorRowFactory::CreateLambda(
        [weak = WeakFromThis(), isSection](Allocator& allocator) noexcept {
            const SharedPtr<AnimationCompositionItemDetails> self = weak.Lock();
            return self ? self->MakeIssueCell(isSection, allocator) : NotReady();
        });
    return layout.AddCustomRow(isSection ? SectionCategory : SegmentCategory, Move(row));
}

Result<void>
AnimationCompositionItemDetails::AddSectionRows(InspectorLayoutBuilder& layout) noexcept {
    using namespace animation_composition_item_details;
    auto done = layout.EditCategory(SectionCategory, InspectorCategoryPriority::TypeSpecific,
                                    SectionTitle());
    done = done && shape_.hasSectionIssue ? AddIssueRow(layout, true) : Move(done);
    if (!done) {
        return done;
    }

    InspectorCustomRow name;
    name.tag = "Name";
    name.name = Text(NameText);
    name.filterText = Text(NameText);
    name.toolTip = Text(NameToolTip);
    name.makeValue =
        InspectorRowFactory::CreateLambda([weak = WeakFromThis()](Allocator& allocator) noexcept {
            const SharedPtr<AnimationCompositionItemDetails> self = weak.Lock();
            return self ? self->MakeNameCell(allocator) : NotReady();
        });
    done = layout.AddCustomRow(SectionCategory, Move(name));
    done = done ? layout.AddCustomRow(SectionCategory, MakeNumberRow(NumberField::SectionStart))
                : Move(done);
    for (const ChoiceField field :
         {ChoiceField::NextSection, ChoiceField::LinkMethod, ChoiceField::LinkSlot}) {
        done = done ? layout.AddCustomRow(SectionCategory, MakeChoiceRow(field)) : Move(done);
    }

    return done;
}

Result<void>
AnimationCompositionItemDetails::AddSegmentRows(InspectorLayoutBuilder& layout) noexcept {
    using namespace animation_composition_item_details;
    auto done = layout.EditCategory(SegmentCategory, InspectorCategoryPriority::TypeSpecific,
                                    SegmentTitle());
    done = done && shape_.hasSegmentIssue ? AddIssueRow(layout, false) : Move(done);
    const WeakPtr<AnimationCompositionItemDetails> weak = WeakFromThis();
    if (done && shape_.hasLongSegment) {
        InspectorCustomRow reset;
        reset.tag = "SyncLength";
        reset.name = Text(ResetLengthText);
        reset.filterText = Text(ResetLengthText);
        reset.makeWholeRow =
            InspectorRowFactory::CreateLambda([weak](Allocator& allocator) noexcept {
                const SharedPtr<AnimationCompositionItemDetails> self = weak.Lock();
                return self ? self->MakeResetLengthCell(allocator) : NotReady();
            });
        done = layout.AddCustomRow(SegmentCategory, Move(reset));
    }

    if (!done) {
        return done;
    }

    InspectorCustomRow animation;
    animation.tag = "Animation";
    animation.name = Text(AnimationText);
    animation.filterText = Text(AnimationText);
    animation.makeValue = InspectorRowFactory::CreateLambda([weak](Allocator& allocator) noexcept {
        const SharedPtr<AnimationCompositionItemDetails> self = weak.Lock();
        return self ? self->MakeAnimationCell(allocator) : NotReady();
    });
    done = layout.AddCustomRow(SegmentCategory, Move(animation));
    for (const NumberField field : {NumberField::ClipStart, NumberField::ClipEnd,
                                    NumberField::PlayRate, NumberField::LoopCount}) {
        done = done ? layout.AddCustomRow(SegmentCategory, MakeNumberRow(field)) : Move(done);
    }

    return done;
}

} // namespace rocks::editor
