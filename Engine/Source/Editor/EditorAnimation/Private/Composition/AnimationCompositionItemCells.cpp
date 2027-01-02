#include "../Details/AnimationCells.h"
#include "../Details/NameChoice.h"
#include "AnimationCompositionEdits.h"
#include "AnimationCompositionItemDetails.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/Composition/AnimationComposition.h>
#include <Animation/Composition/AnimationLinkMethod.generated.h>
#include <Animation/Composition/AnimationLinkMethod.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Inspector/InspectorAssetEntryBox.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <Meta/GeneratedType.h>
#include <Object/EditorDisplayText.h>
#include <Object/NativeClass.h>
#include <ToolElements/PropertyGrid/PropertyGridConstants.h>
#include <UiFramework/Layout/StackPanel.h>

// 고른 섹션과 세그먼트의 칸이다(Docs/Design/AnimationComposition 13.14.8절). 칸은 만들 때 고른
// 것을 함께 쥔다. 다른 것을 고른 뒤 늦게 온 확정도 치던 것에 쓴다.
namespace rocks::editor {

namespace animation_composition_item_cells {

using ElementResult = Result<SharedPtr<ui::Element>>;

constexpr StringView ResetLengthTitle = "Reset Segment Length";

// 배율과 반복 칸을 끌 때의 범위다. 배율은 블렌드의 표본과 같다.
constexpr InspectorSliderRange PlayRateSlider{0.01, 2.0};
constexpr InspectorSliderRange LoopCountSlider{1.0, 20.0};
constexpr double DefaultFactor = 1.0;

// 숫자 칸 하나의 모양이다. title은 실행 취소 목록에 보이는 이름이다.
struct NumberLook {
    StringView tag;
    StringView title;
    TextLiteral name;
    TextLiteral toolTip;
    // 배율이나 횟수다. slider의 범위에서 끌고, 되돌리기 화살표가 DefaultFactor를 쓴다.
    bool isFactor = false;
    InspectorSliderRange slider{};
    // 친 값도 minimum보다 작아지지 않는다.
    bool hasMinimum = false;
    double minimum = 0.0;
    bool isInteger = false;
};

// AnimationCompositionItemDetails::NumberField의 순서다.
constexpr NumberLook NumberLooks[] = {
    {.tag = "StartTime",
     .title = "Set Section Time",
     .name = Loc("AnimationCompositionEditor.Details.SectionTime", "Start Time"),
     .toolTip = Loc("AnimationCompositionEditor.Details.SectionTimeToolTip",
                    "Where the section starts, in seconds. The first section always starts at 0."),
     .hasMinimum = true},
    {.tag = "ClipStart",
     .title = "Set Segment Start Time",
     .name = Loc("AnimationCompositionEditor.Details.ClipStart", "Start Time"),
     .toolTip = Loc("AnimationCompositionEditor.Details.ClipStartToolTip",
                    "First second of the animation that the segment uses."),
     .hasMinimum = true},
    {.tag = "ClipEnd",
     .title = "Set Segment End Time",
     .name = Loc("AnimationCompositionEditor.Details.ClipEnd", "End Time"),
     .toolTip = Loc("AnimationCompositionEditor.Details.ClipEndToolTip",
                    "Last second of the animation that the segment uses."),
     .hasMinimum = true},
    {.tag = "PlayRate",
     .title = "Set Segment Play Rate",
     .name = Loc("AnimationCompositionEditor.Details.PlayRate", "Play Rate"),
     .toolTip = Loc("AnimationCompositionEditor.Details.PlayRateToolTip",
                    "Multiplies the play rate of the animation. A negative value plays it "
                    "backward."),
     .isFactor = true,
     .slider = PlayRateSlider},
    {.tag = "LoopCount",
     .title = "Set Segment Loop Count",
     .name = Loc("AnimationCompositionEditor.Details.LoopCount", "Loop Count"),
     .toolTip = Loc("AnimationCompositionEditor.Details.LoopCountToolTip",
                    "How many times the segment plays its part of the animation."),
     .isFactor = true,
     .slider = LoopCountSlider,
     .hasMinimum = true,
     .minimum = 1.0,
     .isInteger = true}};

// 고르는 칸 하나의 모양이다.
struct ChoiceLook {
    StringView tag;
    StringView title;
    TextLiteral name;
    TextLiteral toolTip;
};

constexpr ChoiceLook ChoiceLooks[] = {
    {"NextSection", "Set Next Section",
     Loc("AnimationCompositionEditor.Details.NextSection", "Next Section"),
     Loc("AnimationCompositionEditor.Details.NextSectionToolTip",
         "The section that plays after this one. A section that leads to itself repeats.")},
    {"LinkMethod", "Set Link Method",
     Loc("AnimationCompositionEditor.Details.LinkMethod", "Link Method"),
     Loc("AnimationCompositionEditor.Details.LinkMethodToolTip",
         "How the section follows the segment under it when segments move: Absolute keeps the "
         "time, "
         "Relative keeps the distance to the start of the segment, and Proportional keeps the "
         "place within it.")},
    {"LinkSlot", "Set Link Slot", Loc("AnimationCompositionEditor.Details.LinkSlot", "Link Slot"),
     Loc("AnimationCompositionEditor.Details.LinkSlotToolTip",
         "The slot track whose segments the section follows.")}};

constexpr TextLiteral NoNextSectionText =
    Loc("AnimationCompositionEditor.Details.NoNextSection", "None",
        {.note = "Choice of the next section: the composition ends after this section."});
constexpr TextLiteral FirstSlotText =
    Loc("AnimationCompositionEditor.Details.FirstSlot", "First Slot");
constexpr TextLiteral ResetLengthText =
    Loc("AnimationCompositionEditor.Details.SyncLength", "Sync with Animation Length");
constexpr TextLiteral ResetLengthToolTip =
    Loc("AnimationCompositionEditor.Details.SyncLengthToolTip",
        "Use the whole animation again. The segment uses a part that the animation no longer has.");

ElementResult NotReady() noexcept {
    return ElementResult::Failure(ErrorCode::NotReady);
}

} // namespace animation_composition_item_cells

// ---- 읽기 ----

Optional<double> AnimationCompositionItemDetails::ReadNumber(NumberField field,
                                                             uint32 number) const noexcept {
    if (args_.edits == nullptr) {
        return {};
    }

    const AnimationCompositionDraft& draft = args_.edits->Draft();
    if (field == NumberField::SectionStart) {
        const auto at = args_.edits->FindSection(number);
        return at ? Optional<double>(static_cast<double>(draft.Sections()[*at].startTime))
                  : Optional<double>();
    }

    const auto at = args_.edits->FindSegment(number);
    const AnimationCompositionSegment* const segment =
        at ? draft.FindSegmentValue(at->track, at->segment) : nullptr;
    if (segment == nullptr) {
        return {};
    }

    switch (field) {
    case NumberField::ClipStart:
        return static_cast<double>(segment->clipStartTime);
    case NumberField::ClipEnd:
        return static_cast<double>(segment->clipEndTime);
    case NumberField::PlayRate:
        return static_cast<double>(segment->playRate);
    case NumberField::LoopCount:
        return static_cast<double>(segment->loopCount);
    case NumberField::SectionStart:
        break;
    }

    return {};
}

Optional<double> AnimationCompositionItemDetails::ReadNumbers(NumberField field, const Items& items,
                                                              bool& isMixed) const noexcept {
    Optional<double> shared;
    isMixed = false;
    // 되돌리기 화살표는 에셋이 바뀐 바로 뒤, 창의 다음 프레임보다 먼저 물을 수 있다.
    if (args_.edits != nullptr) {
        (void)args_.edits->Revision();
    }

    for (const uint32 number :
         field == NumberField::SectionStart ? items.sections.View() : items.segments.View()) {
        const Optional<double> value = ReadNumber(field, number);
        // 없어진 것이 있으면 창의 다음 프레임이 고른 것을 다시 준다.
        if (!value) {
            isMixed = false;
            return {};
        }

        isMixed = isMixed || (shared && !(*shared == *value));
        shared = value;
    }

    return isMixed ? Optional<double>() : shared;
}

Optional<uint32> AnimationCompositionItemDetails::ReadChoice(ChoiceField field,
                                                             uint32 number) const noexcept {
    using namespace animation_composition_item_cells;
    const auto at = args_.edits != nullptr ? args_.edits->FindSection(number) : Optional<uint32>();
    if (!at) {
        return {};
    }

    const AnimationCompositionSection& section = args_.edits->Draft().Sections()[*at];
    switch (field) {
    case ChoiceField::NextSection:
        return PlaceOfName(section.nextSection, shape_.sections.View());
    case ChoiceField::LinkMethod:
        return static_cast<uint32>(section.linkMethod);
    case ChoiceField::LinkSlot:
        return PlaceOfName(section.linkSlot, shape_.slots.View());
    }

    return {};
}

// ---- 쓰기 ----

void AnimationCompositionItemDetails::EditSections(
    StringView title, const Items& items,
    const Delegate<Result<void>(AnimationCompositionSection&)>& change) noexcept {
    if (args_.edits == nullptr) {
        return;
    }

    // 다시 읽어야 번호가 지금 에셋의 자리를 가리킨다.
    AnimationCompositionEdits& edits = *args_.edits;
    (void)edits.Revision();
    Array<uint32> places(allocator_);
    for (const uint32 number : items.sections) {
        const auto at = edits.FindSection(number);
        if (!at || !places.TryPushBack(*at)) {
            return;
        }
    }

    (void)edits.Edit(title, AnimationCompositionDraftEdit::CreateLambda(
                                [&](AnimationCompositionDraft& draft) noexcept {
                                    for (const uint32 at : places) {
                                        AnimationCompositionSection value = draft.Sections()[at];
                                        auto done = change.Execute(value);
                                        done = done ? draft.SetSection(at, value) : Move(done);
                                        if (!done) {
                                            return done;
                                        }
                                    }

                                    return Result<void>::Success();
                                }));
    // 편집이 알리다가 창을 닫을 수 있다.
    if (args_.cells != nullptr) {
        args_.cells->Refresh();
    }
}

void AnimationCompositionItemDetails::EditSegments(
    StringView title, const Items& items,
    const Delegate<Result<void>(AnimationCompositionSegment&)>& change) noexcept {
    if (args_.edits == nullptr) {
        return;
    }

    AnimationCompositionEdits& edits = *args_.edits;
    (void)edits.Revision();
    Array<AnimationCompositionSegmentIndex> places(allocator_);
    for (const uint32 number : items.segments) {
        const auto at = edits.FindSegment(number);
        if (!at || !places.TryPushBack(*at)) {
            return;
        }
    }

    (void)edits.Edit(
        title,
        AnimationCompositionDraftEdit::CreateLambda([&](AnimationCompositionDraft& draft) noexcept {
            for (const AnimationCompositionSegmentIndex& at : places) {
                const AnimationCompositionSegment* const now =
                    draft.FindSegmentValue(at.track, at.segment);
                if (now == nullptr) {
                    return Result<void>::Failure(ErrorCode::NotFound);
                }

                AnimationCompositionSegment value = *now;
                auto done = change.Execute(value);
                done = done ? draft.SetSegment(at.track, at.segment, value) : Move(done);
                if (!done) {
                    return done;
                }
            }

            return Result<void>::Success();
        }));
    if (args_.cells != nullptr) {
        args_.cells->Refresh();
    }
}

void AnimationCompositionItemDetails::WriteNumber(NumberField field, const Items& items,
                                                  double value) noexcept {
    const StringView title =
        animation_composition_item_cells::NumberLooks[static_cast<usize>(field)].title;
    if (field == NumberField::SectionStart) {
        if (items.sections.Size() == 1) {
            args_.setSectionTime.ExecuteIfBound(items.sections[0], value);
        }

        if (args_.cells != nullptr) {
            args_.cells->Refresh();
        }

        return;
    }

    EditSegments(title, items,
                 Delegate<Result<void>(AnimationCompositionSegment&)>::CreateLambda(
                     [field, value](AnimationCompositionSegment& segment) noexcept {
                         switch (field) {
                         case NumberField::ClipStart:
                             segment.clipStartTime = static_cast<float>(value);
                             break;
                         case NumberField::ClipEnd:
                             segment.clipEndTime = static_cast<float>(value);
                             break;
                         case NumberField::PlayRate:
                             segment.playRate = static_cast<float>(value);
                             break;
                         case NumberField::LoopCount:
                             // 칸의 하한이 1이다.
                             segment.loopCount = static_cast<uint32>(math::Max(value, 1.0));
                             break;
                         case NumberField::SectionStart:
                             break;
                         }

                         return Result<void>::Success();
                     }));
}

void AnimationCompositionItemDetails::WriteChoice(ChoiceField field, const Items& items,
                                                  uint32 choice) noexcept {
    // 목록은 지을 때의 것이다. 바뀌었으면 다시 짓기를 기다리는 중이다.
    const Span<const Name> names = field == ChoiceField::NextSection ? shape_.sections.View()
                                   : field == ChoiceField::LinkSlot  ? shape_.slots.View()
                                                                     : Span<const Name>();
    if (field != ChoiceField::LinkMethod && choice > names.Size()) {
        return;
    }

    const Name name = field == ChoiceField::LinkMethod || choice == 0 ? Name() : names[choice - 1];
    EditSections(animation_composition_item_cells::ChoiceLooks[static_cast<usize>(field)].title,
                 items,
                 Delegate<Result<void>(AnimationCompositionSection&)>::CreateLambda(
                     [field, choice, &name](AnimationCompositionSection& section) noexcept {
                         switch (field) {
                         case ChoiceField::NextSection:
                             section.nextSection = name;
                             break;
                         case ChoiceField::LinkMethod:
                             section.linkMethod = static_cast<AnimationLinkMethod>(choice);
                             break;
                         case ChoiceField::LinkSlot:
                             section.linkSlot = name;
                             break;
                         }

                         return Result<void>::Success();
                     }));
}

void AnimationCompositionItemDetails::WriteName(const Items& items, StringView text) noexcept {
    if (items.sections.Size() == 1) {
        args_.renameSection.ExecuteIfBound(items.sections[0], text);
    }

    if (args_.cells != nullptr) {
        args_.cells->Refresh();
    }
}

void AnimationCompositionItemDetails::ResetLength(const Items& items) noexcept {
    if (args_.edits == nullptr) {
        return;
    }

    AnimationCompositionEdits& edits = *args_.edits;
    (void)edits.Revision();
    Array<AnimationCompositionSegmentIndex> places(allocator_);
    for (const uint32 number : items.segments) {
        const auto at = edits.FindSegment(number);
        if (at && edits.SegmentState(at->track, at->segment) ==
                      AnimationCompositionSegmentState::TooLong) {
            if (!places.TryPushBack(*at)) {
                return;
            }
        }
    }

    if (places.IsEmpty()) {
        return;
    }

    (void)edits.Edit(
        animation_composition_item_cells::ResetLengthTitle,
        AnimationCompositionDraftEdit::CreateLambda([&](AnimationCompositionDraft& draft) noexcept {
            for (const AnimationCompositionSegmentIndex& at : places) {
                if (auto done = draft.ResetSegmentLength(at.track, at.segment); !done) {
                    return done;
                }
            }

            return Result<void>::Success();
        }));
    if (args_.cells != nullptr) {
        args_.cells->Refresh();
    }
}

// ---- 칸 ----

InspectorCustomRow AnimationCompositionItemDetails::MakeNumberRow(NumberField field) noexcept {
    using namespace animation_composition_item_cells;
    const NumberLook& look = NumberLooks[static_cast<usize>(field)];
    const WeakPtr<AnimationCompositionItemDetails> weak = WeakFromThis();
    InspectorCustomRow row;
    row.tag = look.tag;
    row.name = Text(look.name);
    row.filterText = Text(look.name);
    row.toolTip = Text(look.toolTip);
    row.makeValue = InspectorRowFactory::CreateLambda([weak, field](Allocator& allocator) noexcept {
        const SharedPtr<AnimationCompositionItemDetails> self = weak.Lock();
        return self ? self->MakeNumberCell(field, allocator) : NotReady();
    });
    if (look.isFactor) {
        row.reset = Delegate<void()>::CreateLambda([weak, field, items = shape_.items]() noexcept {
            if (const SharedPtr<AnimationCompositionItemDetails> self = weak.Lock()) {
                self->WriteNumber(field, *items, DefaultFactor);
            }
        });
        row.resetVisible =
            Delegate<bool()>::CreateLambda([weak, field, items = shape_.items]() noexcept {
                const SharedPtr<AnimationCompositionItemDetails> self = weak.Lock();
                bool isMixed = false;
                const auto value =
                    self ? self->ReadNumbers(field, *items, isMixed) : Optional<double>();
                return isMixed || (value && *value != DefaultFactor);
            });
        // 고칠 수 없는 에셋에서는 화살표도 꺼진다.
        row.enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
            const SharedPtr<AnimationCompositionItemDetails> self = weak.Lock();
            return self && self->CanEdit();
        });
    }

    return row;
}

InspectorCustomRow AnimationCompositionItemDetails::MakeChoiceRow(ChoiceField field) noexcept {
    using namespace animation_composition_item_cells;
    const ChoiceLook& look = ChoiceLooks[static_cast<usize>(field)];
    InspectorCustomRow row;
    row.tag = look.tag;
    row.name = Text(look.name);
    row.filterText = Text(look.name);
    row.toolTip = Text(look.toolTip);
    row.makeValue = InspectorRowFactory::CreateLambda(
        [weak = WeakFromThis(), field](Allocator& allocator) noexcept {
            const SharedPtr<AnimationCompositionItemDetails> self = weak.Lock();
            return self ? self->MakeChoiceCell(field, allocator) : NotReady();
        });
    return row;
}

Result<SharedPtr<ui::Element>>
AnimationCompositionItemDetails::MakeNumberCell(NumberField field, Allocator& allocator) noexcept {
    using namespace animation_composition_item_cells;
    if (args_.cells == nullptr) {
        return NotReady();
    }

    const NumberLook& look = NumberLooks[static_cast<usize>(field)];
    const WeakPtr<AnimationCompositionItemDetails> weak = WeakFromThis();
    AnimationNumberCell cell{
        .read = Delegate<Optional<double>()>::CreateLambda(
            [weak, field, items = shape_.items]() noexcept -> Optional<double> {
                const SharedPtr<AnimationCompositionItemDetails> self = weak.Lock();
                bool isMixed = false;
                return self ? self->ReadNumbers(field, *items, isMixed) : Optional<double>();
            }),
        .mixed = Delegate<bool()>::CreateLambda([weak, field, items = shape_.items]() noexcept {
            const SharedPtr<AnimationCompositionItemDetails> self = weak.Lock();
            bool isMixed = false;
            return self && !self->ReadNumbers(field, *items, isMixed) && isMixed;
        }),
        .write = Delegate<void(double)>::CreateLambda(
            [weak, field, items = shape_.items](double value) noexcept {
                if (const SharedPtr<AnimationCompositionItemDetails> self = weak.Lock()) {
                    self->WriteNumber(field, *items, value);
                }
            }),
        // 시작 시간은 한 섹션만 고친다. 첫 섹션은 늘 0초다.
        .enabled = Delegate<bool()>::CreateLambda([weak, field, items = shape_.items]() noexcept {
            const SharedPtr<AnimationCompositionItemDetails> self = weak.Lock();
            return self && self->CanEdit() &&
                   (field != NumberField::SectionStart ||
                    (items->sections.Size() == 1 && !self->IsFirstSection(*items)));
        }),
        .minimum = look.hasMinimum ? Optional<double>(look.minimum) : Optional<double>(),
        .isInteger = look.isInteger};
    if (look.isFactor) {
        cell.slider = Delegate<Optional<InspectorSliderRange>()>::CreateLambda(
            [range = look.slider]() noexcept { return Optional<InspectorSliderRange>(range); });
    }

    return args_.cells->MakeNumber(allocator, rowUi_, Move(cell));
}

Result<SharedPtr<ui::Element>>
AnimationCompositionItemDetails::MakeChoiceCell(ChoiceField field, Allocator& allocator) noexcept {
    using namespace animation_composition_item_cells;
    if (args_.cells == nullptr || args_.edits == nullptr) {
        return NotReady();
    }

    Array<Text> options(allocator_);
    auto added = Result<void>::Success();
    if (field == ChoiceField::LinkMethod) {
        const auto& schema = GeneratedType<AnimationLinkMethod>::Schema();
        for (const AnimationLinkMethod method :
             {AnimationLinkMethod::Absolute, AnimationLinkMethod::Relative,
              AnimationLinkMethod::Proportional}) {
            auto name = EnumeratorDisplayName(schema, static_cast<uint32>(method));
            if (!name) {
                return ElementResult::Failure(name.Error());
            }

            added = added ? options.TryPushBack(Move(name.Value())) : Move(added);
        }
    } else {
        const bool isSection = field == ChoiceField::NextSection;
        added = options.TryPushBack(Text(isSection ? NoNextSectionText : FirstSlotText));
        for (const Name& name : isSection ? shape_.sections.View() : shape_.slots.View()) {
            added = added ? options.TryPushBack(args_.edits->NameText(name)) : Move(added);
        }
    }

    if (!added) {
        return ElementResult::Failure(added.Error());
    }

    const WeakPtr<AnimationCompositionItemDetails> weak = WeakFromThis();
    return args_.cells->MakeChoice(
        allocator, rowUi_,
        {.options = options.View(),
         // 서로 다르면 아무것도 고르지 않은 모양이고, 고르면 모두에 쓴다.
         .read = Delegate<Optional<uint32>()>::CreateLambda(
             [weak, field, items = shape_.items]() noexcept -> Optional<uint32> {
                 const SharedPtr<AnimationCompositionItemDetails> self = weak.Lock();
                 Optional<uint32> shared;
                 for (const uint32 number : items->sections) {
                     const auto value = self ? self->ReadChoice(field, number) : Optional<uint32>();
                     if (!value || (shared && *shared != *value)) {
                         return {};
                     }

                     shared = value;
                 }

                 return shared;
             }),
         .emptyText = Text(ui::PropertyGridMultipleValues),
         .write = Delegate<void(uint32)>::CreateLambda(
             [weak, field, items = shape_.items](uint32 choice) noexcept {
                 if (const SharedPtr<AnimationCompositionItemDetails> self = weak.Lock()) {
                     self->WriteChoice(field, *items, choice);
                 }
             }),
         .enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
             const SharedPtr<AnimationCompositionItemDetails> self = weak.Lock();
             return self && self->CanEdit();
         })});
}

Result<SharedPtr<ui::Element>>
AnimationCompositionItemDetails::MakeNameCell(Allocator& allocator) noexcept {
    using namespace animation_composition_item_cells;
    if (args_.cells == nullptr) {
        return NotReady();
    }

    const WeakPtr<AnimationCompositionItemDetails> weak = WeakFromThis();
    return args_.cells->MakeTextBox(
        allocator, rowUi_,
        {.read = Delegate<Result<void>(String&)>::CreateLambda(
             [weak, items = shape_.items](String& out) noexcept {
                 const SharedPtr<AnimationCompositionItemDetails> self = weak.Lock();
                 if (!self || self->args_.edits == nullptr || items->sections.Size() != 1) {
                     return Result<void>::Success();
                 }

                 const AnimationCompositionEdits& edits = *self->args_.edits;
                 const auto at = edits.FindSection(items->sections[0]);
                 if (!at) {
                     return Result<void>::Success();
                 }

                 // 이름은 번역하지 않는 글이다.
                 const auto name = ResolveText(edits.NameText(edits.Draft().Sections()[*at].name),
                                               TextContextSnapshot::Source());
                 return name ? out.TryAssign(name.Value().value.View())
                             : Result<void>::Failure(name.Error());
             }),
         // 이름은 겹치지 않는다. 여럿이면 꺼져 있다.
         .mixed = Delegate<bool()>::CreateLambda(
             [items = shape_.items]() noexcept { return items->sections.Size() > 1; }),
         .write = Delegate<void(StringView)>::CreateLambda(
             [weak, items = shape_.items](StringView text) noexcept {
                 if (const SharedPtr<AnimationCompositionItemDetails> self = weak.Lock()) {
                     self->WriteName(*items, text);
                 }
             }),
         .enabled = Delegate<bool()>::CreateLambda([weak, items = shape_.items]() noexcept {
             const SharedPtr<AnimationCompositionItemDetails> self = weak.Lock();
             return self && self->CanEdit() && items->sections.Size() == 1;
         })});
}

Result<SharedPtr<ui::Element>>
AnimationCompositionItemDetails::MakeAnimationCell(Allocator& allocator) noexcept {
    if (args_.cells == nullptr) {
        return animation_composition_item_cells::NotReady();
    }

    const WeakPtr<AnimationCompositionItemDetails> weak = WeakFromThis();
    // 여럿이면 비어 있고 꺼진다.
    const Optional<uint32> only = shape_.items->segments.Size() == 1
                                      ? Optional<uint32>(shape_.items->segments[0])
                                      : Optional<uint32>();
    auto box = InspectorAssetEntryBox::Make(
        allocator, rowUi_,
        {.allowedType = ObjectTypeIdOf<AnimationClip>(),
         .current = Delegate<AssetId()>::CreateLambda([weak, only]() noexcept {
             const SharedPtr<AnimationCompositionItemDetails> self = weak.Lock();
             if (!self || self->args_.edits == nullptr || !only) {
                 return AssetId{};
             }

             const auto at = self->args_.edits->FindSegment(*only);
             return at ? self->args_.edits->SegmentClip(at->track, at->segment) : AssetId{};
         }),
         .onChanged = Delegate<void(AssetId)>::CreateLambda([weak, only](AssetId clip) noexcept {
             if (const SharedPtr<AnimationCompositionItemDetails> self = weak.Lock();
                 self && only) {
                 self->args_.replaceClip.ExecuteIfBound(*only, clip);
                 if (self->args_.cells != nullptr) {
                     self->args_.cells->Refresh();
                 }
             }
         }),
         .allowClear = false,
         .enabled = Delegate<bool()>::CreateLambda([weak, only]() noexcept {
             const SharedPtr<AnimationCompositionItemDetails> self = weak.Lock();
             if (!self || !only || self->args_.edits == nullptr) {
                 return false;
             }

             const auto at = self->args_.edits->FindSegment(*only);
             return at && self->args_.edits->CanReplaceClip(at->track, at->segment);
         }),
         .accepts = Delegate<bool(AssetId)>::CreateLambda([weak, only](AssetId clip) noexcept {
             const SharedPtr<AnimationCompositionItemDetails> self = weak.Lock();
             return self && only && self->args_.couldReplace.IsBound() &&
                    self->args_.couldReplace.Execute(*only, clip);
         })});
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    auto followed = args_.cells->Follow(
        box.Value(), Delegate<void()>::CreateLambda(
                         [target = box.Value().Get()]() noexcept { (void)target->Refresh(); }));
    return followed ? ElementResult::Success(Move(box.Value()))
                    : ElementResult::Failure(followed.Error());
}

Result<SharedPtr<ui::Element>>
AnimationCompositionItemDetails::MakeResetLengthCell(Allocator& allocator) noexcept {
    using namespace animation_composition_item_cells;
    if (args_.cells == nullptr) {
        return NotReady();
    }

    const WeakPtr<AnimationCompositionItemDetails> weak = WeakFromThis();
    auto button = args_.cells->MakeButton(
        allocator, rowUi_,
        {.text = Delegate<Text()>::CreateLambda([]() noexcept { return Text(ResetLengthText); }),
         .toolTip =
             Delegate<Text()>::CreateLambda([]() noexcept { return Text(ResetLengthToolTip); }),
         .enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
             const SharedPtr<AnimationCompositionItemDetails> self = weak.Lock();
             return self && self->CanEdit();
         }),
         .run = Delegate<void()>::CreateLambda([weak, items = shape_.items]() noexcept {
             if (const SharedPtr<AnimationCompositionItemDetails> self = weak.Lock()) {
                 self->ResetLength(*items);
             }
         })});
    auto line =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    if (!button || !line) {
        return ElementResult::Failure(!button ? button.Error() : line.Error());
    }

    // 단추가 행의 폭을 다 쓰지 않게 한다.
    auto placed =
        line.Value()->TryAddSlot(button.Value(), {.alignment = ui::StackAlignment::Center});
    return placed ? ElementResult::Success(Move(line.Value()))
                  : ElementResult::Failure(placed.Error());
}

} // namespace rocks::editor
