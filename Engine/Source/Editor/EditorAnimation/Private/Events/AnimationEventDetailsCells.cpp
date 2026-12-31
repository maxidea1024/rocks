#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Details/AnimationCells.h"
#include "../Details/NameChoice.h"
#include "AnimationEventCommands.h"
#include "AnimationEventDetails.h"
#include "AnimationEventEditing.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/Composition/AnimationLinkMethod.generated.h>
#include <Animation/Composition/AnimationLinkMethod.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <Meta/GeneratedType.h>
#include <Object/EditorDisplayText.h>
#include <ToolElements/PropertyGrid/PropertyGridConstants.h>

// 고른 이벤트의 칸이다(Docs/Design/AnimationComposition 13.16.8절).
namespace rocks::editor {

namespace animation_event_details_cells {

using ElementResult = Result<SharedPtr<ui::Element>>;
using Field = AnimationEventDetails::Field;

enum class CellKind : uint8 {
    Number,
    Check,
    Choice
};

// 칸 하나의 모양이다. title은 실행 취소 목록에 보이는 이름이다. 메뉴와 같은 명령으로 쓰는 값은
// 명령이 제 이름을 쓰므로 비어 있다.
struct FieldLook {
    Field field;
    CellKind kind;
    StringView tag;
    StringView title;
    TextLiteral name;
    TextLiteral toolTip;
};

// AnimationEventDetails::Field의 순서다.
constexpr FieldLook FieldLooks[] = {
    {Field::Time, CellKind::Number, "Time", "", Loc("AnimationEvents.Details.Time", "Time"),
     Loc("AnimationEvents.Details.TimeToolTip", "When the event fires, in seconds.")},
    {Field::Duration, CellKind::Number, "Duration", "",
     Loc("AnimationEvents.Details.Duration", "Duration"),
     Loc("AnimationEvents.Details.DurationToolTip", "How long the event lasts, in seconds.")},
    {Field::WeightThreshold, CellKind::Number, "TriggerWeight", "",
     Loc("AnimationEvents.Details.TriggerWeight", "Minimum Trigger Weight"),
     Loc("AnimationEvents.Details.TriggerWeightToolTip",
         "The event does not fire while the weight of the animation is lower.")},
    {Field::Chance, CellKind::Number, "Chance", "Set Event Chance",
     Loc("AnimationEvents.Details.Chance", "Chance"),
     Loc("AnimationEvents.Details.ChanceToolTip",
         "How likely the event is to fire: 0 is never and 1 is always.")},
    {Field::OnDedicatedServer, CellKind::Check, "OnDedicatedServer",
     "Set Event On Dedicated Server",
     Loc("AnimationEvents.Details.OnDedicatedServer", "On Dedicated Server"),
     Loc("AnimationEvents.Details.OnDedicatedServerToolTip",
         "The event also fires on a dedicated server.")},
    {Field::OnFollower, CellKind::Check, "OnFollower", "Set Event On Follower",
     Loc("AnimationEvents.Details.OnFollower", "On Follower"),
     Loc("AnimationEvents.Details.OnFollowerToolTip",
         "The event also fires when the animation follows another one in a sync group.")},
    {Field::FilterType, CellKind::Choice, "FilterType", "Set Event Filter Type",
     Loc("AnimationEvents.Details.FilterType", "Filter Type"),
     Loc("AnimationEvents.Details.FilterTypeToolTip",
         "What can keep the event from firing. LOD skips it on distant characters.")},
    {Field::FilterLod, CellKind::Number, "FilterLod", "Set Event Filter LOD",
     Loc("AnimationEvents.Details.FilterLod", "Filter LOD"),
     Loc("AnimationEvents.Details.FilterLodToolTip",
         "The event does not fire at this LOD or a lower-detail one.")},
    {Field::LinkMethod, CellKind::Choice, "LinkMethod", "Set Event Link Method",
     Loc("AnimationEvents.Details.LinkMethod", "Link Method"),
     Loc("AnimationEvents.Details.LinkMethodToolTip",
         "How the event follows the segment under it when segments move: Absolute keeps the time, "
         "Relative keeps the distance to the start of the segment, and Proportional keeps the "
         "place within it.")},
    {Field::LinkSlot, CellKind::Choice, "LinkSlot", "Set Event Link Slot",
     Loc("AnimationEvents.Details.LinkSlot", "Link Slot"),
     Loc("AnimationEvents.Details.LinkSlotToolTip",
         "The slot track whose segments the event follows.")},
    {Field::Immediate, CellKind::Check, "Immediate", "",
     Loc("AnimationEvents.Details.Immediate", "Immediate"),
     Loc("AnimationEvents.Details.ImmediateToolTip",
         "Calls the handlers at the exact time of the event. If a handler jumps to another "
         "section, the rest of the frame plays there.")}};

static_assert(sizeof(FieldLooks) / sizeof(FieldLooks[0]) == static_cast<usize>(Field::Count));

constexpr TextLiteral NameText = Loc("AnimationEvents.Details.Name", "Name");
constexpr TextLiteral NameToolTip =
    Loc("AnimationEvents.Details.NameToolTip", "The name that handlers of the event look for.");
constexpr TextLiteral TypeText = Loc("AnimationEvents.Details.Type", "Type");
constexpr TextLiteral TypeToolTip =
    Loc("AnimationEvents.Details.TypeToolTip",
        "The kind of the event, which selects the handler that runs. It can be empty.");
constexpr TextLiteral FirstSlotText = Loc("AnimationEvents.Details.FirstSlot", "First Slot");
constexpr TextLiteral ManySettingsText =
    Loc("AnimationEvents.Details.ManySettings", "Select one event to edit its settings");

// 확률과 가중치의 범위다.
constexpr InspectorSliderRange UnitRange{0.0, 1.0};

const FieldLook& LookOf(Field field) noexcept {
    return FieldLooks[static_cast<usize>(field)];
}

// 0부터 1까지의 비율인지다.
bool IsUnit(Field field) noexcept {
    return field == Field::WeightThreshold || field == Field::Chance;
}

// 시간과 길이에는 되돌릴 기본값이 없다.
bool HasDefault(Field field) noexcept {
    return field != Field::Time && field != Field::Duration;
}

ElementResult NotReady() noexcept {
    return ElementResult::Failure(ErrorCode::NotReady);
}

// 필드 하나를 바꾼다. slot은 LinkSlot일 때의 이름이다.
void SetField(Field field, ClipEvent& event, double value, Name slot) noexcept {
    switch (field) {
    case Field::Chance:
        event.triggerChance = static_cast<float>(value);
        break;
    case Field::OnDedicatedServer:
        event.triggerOnDedicatedServer = value != 0.0;
        break;
    case Field::OnFollower:
        event.triggerOnFollower = value != 0.0;
        break;
    case Field::FilterType:
        event.filterType = static_cast<ClipEventFilterType>(static_cast<uint8>(value));
        break;
    case Field::FilterLod:
        event.filterLod = static_cast<int32>(value);
        break;
    case Field::LinkMethod:
        event.linkMethod = static_cast<AnimationLinkMethod>(static_cast<uint8>(value));
        break;
    case Field::LinkSlot:
        event.linkSlot = slot;
        break;
    case Field::Time:
    case Field::Duration:
    case Field::WeightThreshold:
    case Field::Immediate:
    case Field::Count:
        // 메뉴와 같은 명령으로 쓴다(Write).
        break;
    }
}

} // namespace animation_event_details_cells

// ---- 읽기 ----

bool AnimationEventDetails::CanEdit() const noexcept {
    return args_.editing != nullptr && args_.editing->CanEdit();
}

bool AnimationEventDetails::CanEditField(Field field, const Numbers& events) const noexcept {
    constexpr double ByLod = static_cast<double>(static_cast<uint8>(ClipEventFilterType::Lod));
    return CanEdit() && (field != Field::FilterLod ||
                         ReadAll(Field::FilterType, events).value == Optional<double>(ByLod));
}

Optional<double> AnimationEventDetails::ReadValue(Field field,
                                                  const ClipEvent& event) const noexcept {
    switch (field) {
    case Field::Time:
        return static_cast<double>(event.time);
    case Field::Duration:
        return static_cast<double>(event.duration);
    case Field::WeightThreshold:
        return static_cast<double>(event.triggerWeightThreshold);
    case Field::Chance:
        return static_cast<double>(event.triggerChance);
    case Field::OnDedicatedServer:
        return event.triggerOnDedicatedServer ? 1.0 : 0.0;
    case Field::OnFollower:
        return event.triggerOnFollower ? 1.0 : 0.0;
    case Field::FilterType:
        return static_cast<double>(static_cast<uint8>(event.filterType));
    case Field::FilterLod:
        return static_cast<double>(event.filterLod);
    case Field::LinkMethod:
        return static_cast<double>(static_cast<uint8>(event.linkMethod));
    case Field::LinkSlot: {
        const Optional<uint32> place = PlaceOfName(event.linkSlot, shape_.slots.View());
        return place ? Optional<double>(static_cast<double>(*place)) : Optional<double>();
    }
    case Field::Immediate:
        return event.immediate ? 1.0 : 0.0;
    case Field::Count:
        break;
    }

    return {};
}

Optional<double> AnimationEventDetails::Read(Field field, uint32 number) const noexcept {
    const Optional<uint32> at =
        args_.editing != nullptr ? args_.editing->FindEvent(number) : Optional<uint32>();
    if (!at) {
        return {};
    }

    if (field == Field::Time || field == Field::Duration) {
        const Interval<double> shown = args_.editing->ShownTime(*at);
        // 시작이 비유한이면 길이를 끝에서 뺄 수 없다.
        if (field == Field::Time) {
            return shown.min;
        }

        if (math::IsFinite(shown.Size())) {
            return shown.Size();
        }
    }

    return ReadValue(field, args_.editing->Draft().Events()[*at]);
}

AnimationEventDetails::Shared AnimationEventDetails::ReadAll(Field field,
                                                             const Numbers& events) const noexcept {
    Shared shared;
    // 되돌리기 화살표는 에셋이 바뀐 바로 뒤, 창의 다음 프레임보다 먼저 물을 수 있다.
    if (args_.editing != nullptr) {
        (void)args_.editing->Revision();
    }

    for (const uint32 number : events) {
        const Optional<double> value = Read(field, number);
        // 없어진 것이 있으면 창의 다음 프레임이 고른 것을 다시 준다.
        if (!value) {
            return {};
        }

        shared.isMixed = shared.isMixed || (shared.value && !(*shared.value == *value));
        shared.value = value;
    }

    if (shared.isMixed) {
        shared.value.Reset();
    }

    return shared;
}

Optional<Name> AnimationEventDetails::ReadName(bool isType, const Numbers& events,
                                               bool& isMixed) const noexcept {
    isMixed = false;
    Optional<Name> shared;
    for (const uint32 number : events) {
        const Optional<uint32> at =
            args_.editing != nullptr ? args_.editing->FindEvent(number) : Optional<uint32>();
        if (!at) {
            isMixed = false;
            return {};
        }

        const ClipEvent& event = args_.editing->Draft().Events()[*at];
        const Name name = isType ? event.type : event.name;
        isMixed = isMixed || (shared && !(*shared == name));
        shared = name;
    }

    return isMixed ? Optional<Name>() : shared;
}

Text AnimationEventDetails::IssueText(const Numbers& events) const noexcept {
    for (const uint32 number : events) {
        const Optional<uint32> at =
            args_.editing != nullptr ? args_.editing->FindEvent(number) : Optional<uint32>();
        Text issue = at ? args_.editing->IssueText(*at) : Text();
        if (!issue.IsEmpty()) {
            return issue;
        }
    }

    return Text();
}

// ---- 쓰기 ----

void AnimationEventDetails::RefreshCells() noexcept {
    // 편집이 알리다가 창을 닫을 수 있다.
    if (args_.cells != nullptr) {
        args_.cells->Refresh();
    }
}

void AnimationEventDetails::Write(Field field, const Numbers& events, double value) noexcept {
    using namespace animation_event_details_cells;
    if (args_.commands == nullptr) {
        return;
    }

    AnimationEventCommands& commands = *args_.commands;
    const Span<const uint32> numbers = events.View();
    const double written =
        IsUnit(field) ? math::Clamp(value, UnitRange.low, UnitRange.high) : value;
    switch (field) {
    case Field::Time:
        commands.SetTime(numbers, written);
        break;
    case Field::Duration:
        commands.SetDuration(numbers, written);
        break;
    case Field::WeightThreshold:
        commands.SetWeightThreshold(numbers, written);
        break;
    case Field::Immediate:
        commands.SetImmediate(numbers, written != 0.0);
        break;
    default: {
        Name slot;
        if (field == Field::LinkSlot && written > 0.0) {
            // 목록은 지을 때의 것이다. 바뀌었으면 다시 짓기를 기다리는 중이다.
            const auto place = static_cast<usize>(written);
            if (place > shape_.slots.Size()) {
                return;
            }

            slot = shape_.slots[place - 1];
        }

        const StringView title = LookOf(field).title;
        commands.Change(title, title, numbers,
                        AnimationEventCommands::EventChange::CreateLambda(
                            [field, written, slot](ClipEvent& event) noexcept {
                                SetField(field, event, written, slot);
                            }));
        break;
    }
    }

    RefreshCells();
}

// ---- 행 ----

InspectorCustomRow AnimationEventDetails::MakeRow(Field field) noexcept {
    using namespace animation_event_details_cells;
    const FieldLook& look = LookOf(field);
    const WeakPtr<AnimationEventDetails> weak = WeakFromThis();
    InspectorCustomRow row;
    row.tag = look.tag;
    row.name = Text(look.name);
    row.filterText = Text(look.name);
    row.toolTip = Text(look.toolTip);
    row.makeValue = InspectorRowFactory::CreateLambda([weak, field](Allocator& allocator) noexcept {
        const SharedPtr<AnimationEventDetails> self = weak.Lock();
        return self ? self->MakeCell(field, allocator) : NotReady();
    });
    row.enabled = Delegate<bool()>::CreateLambda([weak, field, events = shape_.events]() noexcept {
        const SharedPtr<AnimationEventDetails> self = weak.Lock();
        return self && self->CanEditField(field, *events);
    });
    if (!HasDefault(field)) {
        return row;
    }

    row.reset = Delegate<void()>::CreateLambda([weak, field, events = shape_.events]() noexcept {
        const SharedPtr<AnimationEventDetails> self = weak.Lock();
        const Optional<double> value =
            self ? self->ReadValue(field, ClipEvent{}) : Optional<double>();
        if (value) {
            self->Write(field, *events, *value);
        }
    });
    row.resetVisible =
        Delegate<bool()>::CreateLambda([weak, field, events = shape_.events]() noexcept {
            const SharedPtr<AnimationEventDetails> self = weak.Lock();
            if (!self) {
                return false;
            }

            const Shared now = self->ReadAll(field, *events);
            return now.isMixed ||
                   (now.value && !(now.value == self->ReadValue(field, ClipEvent{})));
        });
    return row;
}

InspectorCustomRow AnimationEventDetails::MakeNameRow(bool isType) noexcept {
    using namespace animation_event_details_cells;
    InspectorCustomRow row;
    row.tag = isType ? "Type" : "Name";
    row.name = Text(isType ? TypeText : NameText);
    row.filterText = Text(isType ? TypeText : NameText);
    row.toolTip = Text(isType ? TypeToolTip : NameToolTip);
    row.makeValue = InspectorRowFactory::CreateLambda(
        [weak = WeakFromThis(), isType](Allocator& allocator) noexcept {
            const SharedPtr<AnimationEventDetails> self = weak.Lock();
            return self ? self->MakeNameCell(isType, allocator) : NotReady();
        });
    return row;
}

// ---- 칸 ----

Result<SharedPtr<ui::Element>> AnimationEventDetails::MakeCell(Field field,
                                                               Allocator& allocator) noexcept {
    using namespace animation_event_details_cells;
    if (args_.cells == nullptr) {
        return NotReady();
    }

    switch (LookOf(field).kind) {
    case CellKind::Number:
        return MakeNumberCell(field, allocator);
    case CellKind::Check:
        return MakeCheckCell(field, allocator);
    case CellKind::Choice:
        break;
    }

    return MakeChoiceCell(field, allocator);
}

Result<SharedPtr<ui::Element>>
AnimationEventDetails::MakeNumberCell(Field field, Allocator& allocator) noexcept {
    using namespace animation_event_details_cells;
    const WeakPtr<AnimationEventDetails> weak = WeakFromThis();
    AnimationNumberCell cell{
        .read = Delegate<Optional<double>()>::CreateLambda(
            [weak, field, events = shape_.events]() noexcept -> Optional<double> {
                const SharedPtr<AnimationEventDetails> self = weak.Lock();
                return self ? self->ReadAll(field, *events).value : Optional<double>();
            }),
        .mixed = Delegate<bool()>::CreateLambda([weak, field, events = shape_.events]() noexcept {
            const SharedPtr<AnimationEventDetails> self = weak.Lock();
            return self && self->ReadAll(field, *events).isMixed;
        }),
        .write = Delegate<void(double)>::CreateLambda(
            [weak, field, events = shape_.events](double value) noexcept {
                if (const SharedPtr<AnimationEventDetails> self = weak.Lock()) {
                    self->Write(field, *events, value);
                }
            }),
        .enabled = Delegate<bool()>::CreateLambda([weak, field, events = shape_.events]() noexcept {
            const SharedPtr<AnimationEventDetails> self = weak.Lock();
            return self && self->CanEditField(field, *events);
        }),
        .minimum = Optional<double>(0.0),
        .isInteger = field == Field::FilterLod};
    if (IsUnit(field)) {
        cell.slider = Delegate<Optional<InspectorSliderRange>()>::CreateLambda(
            []() noexcept { return Optional<InspectorSliderRange>(UnitRange); });
    }

    return args_.cells->MakeNumber(allocator, rowUi_, Move(cell));
}

Result<SharedPtr<ui::Element>> AnimationEventDetails::MakeCheckCell(Field field,
                                                                    Allocator& allocator) noexcept {
    const WeakPtr<AnimationEventDetails> weak = WeakFromThis();
    return args_.cells->MakeCheck(
        allocator, rowUi_,
        {.read = Delegate<Optional<bool>()>::CreateLambda(
             [weak, field, events = shape_.events]() noexcept -> Optional<bool> {
                 const SharedPtr<AnimationEventDetails> self = weak.Lock();
                 const Optional<double> value =
                     self ? self->ReadAll(field, *events).value : Optional<double>();
                 return value ? Optional<bool>(*value != 0.0) : Optional<bool>();
             }),
         .mixed = Delegate<bool()>::CreateLambda([weak, field, events = shape_.events]() noexcept {
             const SharedPtr<AnimationEventDetails> self = weak.Lock();
             return self && self->ReadAll(field, *events).isMixed;
         }),
         .write = Delegate<void(bool)>::CreateLambda(
             [weak, field, events = shape_.events](bool isOn) noexcept {
                 if (const SharedPtr<AnimationEventDetails> self = weak.Lock()) {
                     self->Write(field, *events, isOn ? 1.0 : 0.0);
                 }
             }),
         .enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
             const SharedPtr<AnimationEventDetails> self = weak.Lock();
             return self && self->CanEdit();
         })});
}

Result<SharedPtr<ui::Element>>
AnimationEventDetails::MakeChoiceCell(Field field, Allocator& allocator) noexcept {
    using namespace animation_event_details_cells;
    Array<Text> options(allocator_);
    auto added = Result<void>::Success();
    const auto addEnumerator = [&](const EnumSchema& schema, uint32 value) noexcept {
        auto name = EnumeratorDisplayName(schema, value);
        added = !added ? Move(added)
                : name ? options.TryPushBack(Move(name.Value()))
                       : Result<void>::Failure(name.Error());
    };
    // 항목의 자리가 값이다.
    if (field == Field::FilterType) {
        for (const ClipEventFilterType type :
             {ClipEventFilterType::NoFiltering, ClipEventFilterType::Lod}) {
            addEnumerator(GeneratedType<ClipEventFilterType>::Schema(), static_cast<uint32>(type));
        }
    } else if (field == Field::LinkMethod) {
        for (const AnimationLinkMethod method :
             {AnimationLinkMethod::Absolute, AnimationLinkMethod::Relative,
              AnimationLinkMethod::Proportional}) {
            addEnumerator(GeneratedType<AnimationLinkMethod>::Schema(),
                          static_cast<uint32>(method));
        }
    } else {
        added = options.TryPushBack(Text(FirstSlotText));
        for (const Name& name : shape_.slots) {
            added = added ? options.TryPushBack(args_.editing->NameText(name)) : Move(added);
        }
    }

    if (!added) {
        return ElementResult::Failure(added.Error());
    }

    const WeakPtr<AnimationEventDetails> weak = WeakFromThis();
    return args_.cells->MakeChoice(
        allocator, rowUi_,
        {.options = options.View(),
         .read = Delegate<Optional<uint32>()>::CreateLambda(
             [weak, field, events = shape_.events]() noexcept -> Optional<uint32> {
                 const SharedPtr<AnimationEventDetails> self = weak.Lock();
                 const Optional<double> value =
                     self ? self->ReadAll(field, *events).value : Optional<double>();
                 return value ? Optional<uint32>(static_cast<uint32>(*value)) : Optional<uint32>();
             }),
         .emptyText = Text(ui::PropertyGridMultipleValues),
         .write = Delegate<void(uint32)>::CreateLambda(
             [weak, field, events = shape_.events](uint32 choice) noexcept {
                 if (const SharedPtr<AnimationEventDetails> self = weak.Lock()) {
                     self->Write(field, *events, static_cast<double>(choice));
                 }
             }),
         .enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
             const SharedPtr<AnimationEventDetails> self = weak.Lock();
             return self && self->CanEdit();
         })});
}

Result<SharedPtr<ui::Element>> AnimationEventDetails::MakeNameCell(bool isType,
                                                                   Allocator& allocator) noexcept {
    if (args_.cells == nullptr) {
        return animation_event_details_cells::NotReady();
    }

    const WeakPtr<AnimationEventDetails> weak = WeakFromThis();
    return args_.cells->MakeTextBox(
        allocator, rowUi_,
        {.read = Delegate<Result<void>(String&)>::CreateLambda(
             [weak, isType, events = shape_.events](String& out) noexcept {
                 const SharedPtr<AnimationEventDetails> self = weak.Lock();
                 bool isMixed = false;
                 const Optional<Name> name =
                     self ? self->ReadName(isType, *events, isMixed) : Optional<Name>();
                 if (!name) {
                     return Result<void>::Success();
                 }

                 // 이름은 번역하지 않는 글이다.
                 const auto text = ResolveText(self->args_.editing->NameText(*name),
                                               TextContextSnapshot::Source());
                 return text ? out.TryAssign(text.Value().value.View())
                             : Result<void>::Failure(text.Error());
             }),
         .mixed = Delegate<bool()>::CreateLambda([weak, isType, events = shape_.events]() noexcept {
             const SharedPtr<AnimationEventDetails> self = weak.Lock();
             bool isMixed = false;
             return self && !self->ReadName(isType, *events, isMixed) && isMixed;
         }),
         .write = Delegate<void(StringView)>::CreateLambda(
             [weak, isType, events = shape_.events](StringView text) noexcept {
                 const SharedPtr<AnimationEventDetails> self = weak.Lock();
                 if (!self || self->args_.commands == nullptr) {
                     return;
                 }

                 if (isType) {
                     self->args_.commands->SetType(events->View(), text);
                 } else {
                     self->args_.commands->Rename(events->View(), text);
                 }

                 self->RefreshCells();
             }),
         .enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
             const SharedPtr<AnimationEventDetails> self = weak.Lock();
             return self && self->CanEdit();
         })});
}

Result<SharedPtr<ui::Element>> AnimationEventDetails::MakeIssueCell(Allocator& allocator) noexcept {
    if (args_.cells == nullptr) {
        return animation_event_details_cells::NotReady();
    }

    return args_.cells->MakeIssue(
        allocator, rowUi_,
        Delegate<Text()>::CreateLambda([weak = WeakFromThis(), events = shape_.events]() noexcept {
            const SharedPtr<AnimationEventDetails> self = weak.Lock();
            return self ? self->IssueText(*events) : Text();
        }));
}

Result<SharedPtr<ui::Element>>
AnimationEventDetails::MakeManySettingsCell(Allocator& allocator) noexcept {
    using namespace animation_event_details_cells;
    if (args_.cells == nullptr) {
        return NotReady();
    }

    return args_.cells->MakeText(allocator, rowUi_, Delegate<Text()>::CreateLambda([]() noexcept {
                                     return Text(ManySettingsText);
                                 }));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
