#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorInputActionsLog.h"
#include "InputBindingGroups.h"
#include "InputContextLayout.h"
#include "InputKeyBox.h"
#include "InputKeyLabels.h"
#include "InputMappingRow.h"
#include "InputRuleText.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Inspector/InspectorAssetEntryBox.h>
#include <InputActions/InputAction.generated.h>
#include <InputActions/InputAction.h>
#include <InputActions/InputContext.generated.h>
#include <InputActions/InputContext.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <ToolElements/Controls/IconButton.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// 입력 컨텍스트 창의 매핑 배치 짓기다(InputContextLayout.h). 편집과 다시 짓기 판단은
// InputContextLayout.cpp다.
namespace rocks::editor {

namespace {

constexpr StringView MappingsCategory = "Mappings";
constexpr StringView RegistrationCategory = "Registration";
constexpr StringView BaseListTag = "BaseMappings";
constexpr StringView ProfilesTag = "Profiles";
constexpr StringView BaseListPath = "data.bindings";
constexpr usize TagInlineBytes = 128;
constexpr usize PathInlineBytes = 96;
constexpr float HeaderGap = 4.0f;
// 매핑 하나의 자식 행 수 상한이다(트리거, 모디파이어, 액션의 것 둘, 설정 둘).
constexpr uint32 MaxMappingRows = 6;
// 매핑 말고 언제나 있는 행이다(등록 방식, 넘침 알림).
constexpr uint32 FixedRows = 2;
// 상한에 걸려도 보이는 묶음이다(프로필 머리).
constexpr uint32 FixedGroups = 1;

constexpr TextLiteral MappingsText = Loc("InputEditor.Mapping.Mappings", "Mappings");
constexpr TextLiteral ProfilesText =
    Loc("InputEditor.Mapping.Profiles", "Mapping Profile Overrides");
constexpr TextLiteral RegistrationText = Loc("InputEditor.Mapping.Registration", "Registration");
constexpr TextLiteral AddActionToolTipText =
    Loc("InputEditor.Mapping.AddAction", "Add an action mapping");
constexpr TextLiteral CannotAddToolTipText = Loc(
    "InputEditor.Mapping.CannotAdd", "Cannot add an action mapping while an empty mapping exists");
constexpr TextLiteral ClearToolTipText =
    Loc("InputEditor.Mapping.Clear", "Remove all action mappings");
constexpr TextLiteral AddKeyToolTipText =
    Loc("InputEditor.Mapping.AddKey", "Add a mapping for this action");
constexpr TextLiteral RemoveActionToolTipText =
    Loc("InputEditor.Mapping.RemoveAction", "Remove this action and its mappings");
constexpr TextLiteral RemoveKeyToolTipText =
    Loc("InputEditor.Mapping.RemoveKey", "Remove this mapping");
constexpr TextLiteral AddProfileToolTipText =
    Loc("InputEditor.Mapping.AddProfile", "Add a mapping profile");
constexpr TextLiteral ClearProfilesToolTipText =
    Loc("InputEditor.Mapping.ClearProfiles", "Remove all mapping profiles");
constexpr TextLiteral RemoveProfileToolTipText =
    Loc("InputEditor.Mapping.RemoveProfile", "Remove this profile and its mappings");
constexpr TextLiteral ActionTriggersText =
    Loc("InputEditor.Mapping.ActionTriggers", "Action Triggers");
constexpr TextLiteral ActionModifiersText =
    Loc("InputEditor.Mapping.ActionModifiers", "Action Modifiers");
constexpr TextLiteral OverflowText =
    Loc("InputEditor.Mapping.Overflow",
        "{Count} more entries are not shown because the list is too long.");
constexpr TextLiteral FailedText =
    Loc("InputEditor.Mapping.Failed", "The mappings could not be shown ({Error}).");

using ElementResult = Result<SharedPtr<ui::Element>>;

// 다시 짓기를 기다리는 줄의 자리다.
ElementResult MakeBlank(Allocator& allocator) noexcept {
    auto blank = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    return blank ? ElementResult::Success(SharedPtr<ui::Element>(blank.Value()))
                 : ElementResult::Failure(blank.Error());
}

Result<InspectorCustomRow> FieldRow(StringView tag, StringBuilderBase& path, StringView mapping,
                                    StringView field) noexcept {
    path.Clear();
    if (auto built = path.TryAppendFormat("{}.{}", mapping, field); !built) {
        return Result<InspectorCustomRow>::Failure(built.Error());
    }

    InspectorCustomRow row;
    row.tag = tag;
    row.field = path.View();
    return Result<InspectorCustomRow>::Success(Move(row));
}

} // namespace

struct InputContextLayout::Build {
    InspectorLayoutBuilder& layout;
    WeakPtr<InputContextLayout> weak;
    Reveal reveal{};
    uint32 groups = FixedGroups;
    uint32 rows = FixedRows;
    // 상한 때문에 빠진 매핑과 프로필 수다.
    uint64 hidden = 0;

    bool HasRoom(uint32 moreGroups, uint32 moreRows) const noexcept {
        return groups + moreGroups <= InspectorMaxCustomGroups &&
               rows + moreRows <= InspectorMaxCustomRows;
    }

    Result<void> AddGroup(InspectorCustomGroup&& group) noexcept {
        const uint32 added = static_cast<uint32>(group.rows.Size());
        Result<void> result = layout.AddCustomGroup(MappingsCategory, Move(group));
        if (result) {
            ++groups;
            rows += added;
        }

        return result;
    }
};

Result<void> InputContextLayout::Customize(InspectorLayoutBuilder& layout) noexcept {
    // 이 뒤로는 실패를 돌려주지 않는다. 실패한 배치의 기록은 버려져 숨긴 필드가 다시 나오고,
    // 거기서는 매핑을 actions와 어긋나게 고칠 수 있다.
    if (auto hidden = layout.HideField("data"); !hidden) {
        return hidden;
    }

    refresh_ = layout.RefreshRequest();
    rowUi_ = layout.RowUi();
    places_.Clear();
    Build build{
        .layout = layout, .weak = WeakFromThis(), .reveal = reveal_ ? reveal_.Value() : Reveal{}};
    reveal_.Reset();
    if (auto built = AddMappings(build); !built) {
        Log::Error(LogEditorInputActions, "The input mappings could not be shown ({Error})",
                   ErrorCodeName(built.Error()));
        // 이것도 실패하면 범주가 빈 채로 남는다. 까닭은 위의 로그에 있다.
        (void)AddNoteRow(build,
                         Text::Format(Text(FailedText),
                                      {{"Error", Text::FromValue(ErrorCodeName(built.Error()))}}));
    }

    InspectorCustomRow tracking;
    tracking.tag = "RegistrationTracking";
    tracking.field = "data.registrationTracking";
    Result<void> added = layout.EditCategory(RegistrationCategory,
                                             InspectorCategoryPriority::Default, RegistrationText);
    if (added) {
        added = layout.AddCustomRow(RegistrationCategory, Move(tracking));
    }

    if (!added) {
        Log::Error(LogEditorInputActions,
                   "The registration of the input context could not be shown ({Error})",
                   ErrorCodeName(added.Error()));
    }

    return Result<void>::Success();
}

Result<void> InputContextLayout::AddMappings(Build& build) noexcept {
    if (auto named = build.layout.EditCategory(MappingsCategory,
                                               InspectorCategoryPriority::Important, MappingsText);
        !named) {
        return named;
    }

    if (auto updated = UpdateShown(); !updated) {
        return Result<void>::Failure(updated.Error());
    }

    const input::InputContext* context = Context();
    if (context == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto added = AddMappingList(build, BaseInputMappings, BaseListTag, {},
                                    context->data.bindings.View());
        !added) {
        return added;
    }

    if (auto added = AddProfiles(build, context->data.profileOverrides.View()); !added) {
        return added;
    }

    return build.hidden > 0
               ? AddNoteRow(build, Text::Format(Text(OverflowText), {{"Count", build.hidden}}))
               : Result<void>::Success();
}

Result<void> InputContextLayout::AddMappingList(Build& build, uint32 list, StringView tag,
                                                StringView parent,
                                                Span<const input::InputBinding> bindings) noexcept {
    if (!build.HasRoom(1, 0)) {
        build.hidden += bindings.Size();
        return Result<void>::Success();
    }

    InspectorCustomGroup group;
    group.tag = tag;
    group.parent = parent;
    group.name = Text(MappingsText);
    group.expandOnBuild = build.reveal.list && build.reveal.list.Value() == list;
    group.makeWholeRow = InspectorRowFactory::CreateLambda(
        [weak = build.weak, number = build_, list](Allocator& allocator) noexcept {
            const SharedPtr<InputContextLayout> self = weak.Lock();
            return self ? self->MakeHeader(allocator, number, Header::Mappings, list)
                        : MakeBlank(allocator);
        });
    const auto act = [weak = build.weak, number = build_, list](const auto& call) noexcept {
        const SharedPtr<InputContextLayout> self = weak.Lock();
        if (self && self->build_ == number) {
            call(*self, list);
        }
    };
    group.copy = Delegate<void()>::CreateLambda([act]() noexcept {
        act([](InputContextLayout& self, uint32 which) noexcept { self.CopyMappings(which); });
    });
    group.canCopy = Delegate<bool()>::CreateLambda([hasAny = !bindings.IsEmpty()]() noexcept {
        // 매핑의 수가 바뀌면 줄을 다시 짓는다.
        return hasAny;
    });
    group.paste = Delegate<void()>::CreateLambda([act]() noexcept {
        act([](InputContextLayout& self, uint32 which) noexcept { self.PasteMappings(which); });
    });
    group.canPaste = Delegate<bool()>::CreateLambda([weak = build.weak]() noexcept {
        const SharedPtr<InputContextLayout> self = weak.Lock();
        return self && self->CanPasteMappings();
    });
    if (auto added = build.AddGroup(Move(group)); !added) {
        return added;
    }

    SystemAllocator scratch;
    InputBindingGroups actions(scratch);
    if (auto grouped = actions.TryBuild(bindings); !grouped) {
        return grouped;
    }

    for (usize index = 0; index < actions.Count(); ++index) {
        const InputMappingRowPlace place{.list = list,
                                         .action = actions.Action(index),
                                         .position = static_cast<uint32>(index),
                                         .isGroup = true,
                                         .build = build_};
        if (auto added = AddActionGroup(build, place, tag, bindings, actions.Bindings(index));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> InputContextLayout::AddActionGroup(Build& build, const InputMappingRowPlace& place,
                                                StringView parent,
                                                Span<const input::InputBinding> bindings,
                                                Span<const uint32> members) noexcept {
    if (!build.HasRoom(1, 0)) {
        build.hidden += members.Size();
        return Result<void>::Success();
    }

    const uint32 row = static_cast<uint32>(places_.Size());
    if (auto added = places_.TryPushBack(place); !added) {
        return added;
    }

    StringBuilder<TagInlineBytes> tag(allocator_);
    if (auto built = tag.TryAppendFormat("{}.{}", parent, place.action); !built) {
        return built;
    }

    InspectorCustomGroup group;
    group.tag = tag.View();
    group.parent = parent;
    group.name = ActionName(place.action);
    group.expandOnBuild = build.reveal.list && build.reveal.list.Value() == place.list &&
                          build.reveal.action && build.reveal.action.Value() == place.action;
    group.makeWholeRow = InspectorRowFactory::CreateLambda(
        [weak = build.weak, number = build_, row](Allocator& allocator) noexcept {
            const SharedPtr<InputContextLayout> self = weak.Lock();
            return self ? self->MakeRow(allocator, number, row) : MakeBlank(allocator);
        });
    if (auto added = build.AddGroup(Move(group)); !added) {
        return added;
    }

    for (usize position = 0; position < members.Size(); ++position) {
        InputMappingRowPlace member = place;
        member.index = members[position];
        member.position = static_cast<uint32>(position);
        member.isGroup = false;
        if (auto added = AddMappingGroup(build, member, tag.View(), bindings[member.index]);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> InputContextLayout::AddMappingGroup(Build& build, const InputMappingRowPlace& place,
                                                 StringView parent,
                                                 const input::InputBinding& binding) noexcept {
    if (!build.HasRoom(1, MaxMappingRows)) {
        ++build.hidden;
        return Result<void>::Success();
    }

    const uint32 row = static_cast<uint32>(places_.Size());
    if (auto added = places_.TryPushBack(place); !added) {
        return added;
    }

    StringBuilder<TagInlineBytes> tag(allocator_);
    StringBuilder<PathInlineBytes> mapping(allocator_);
    Result<void> built = tag.TryAppendFormat("{}.{}", parent, place.position);
    if (built) {
        built = place.list == BaseInputMappings
                    ? mapping.TryAppendFormat("{}[{}]", BaseListPath, place.index)
                    : mapping.TryAppendFormat("data.profileOverrides[{}].bindings[{}]", place.list,
                                              place.index);
    }

    if (!built) {
        return built;
    }

    InspectorCustomRow rows[MaxMappingRows];
    StringBuilder<PathInlineBytes> paths[4] = {
        StringBuilder<PathInlineBytes>(allocator_), StringBuilder<PathInlineBytes>(allocator_),
        StringBuilder<PathInlineBytes>(allocator_), StringBuilder<PathInlineBytes>(allocator_)};
    usize count = 0;
    usize path = 0;
    const auto addField = [&](StringView name, StringView field) noexcept -> Result<void> {
        auto made = FieldRow(name, paths[path++], mapping.View(), field);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        rows[count++] = Move(made.Value());
        return Result<void>::Success();
    };
    const auto addRules = [&](StringView name, const TextLiteral& text, bool isTriggers) noexcept {
        InspectorCustomRow& rules = rows[count++];
        rules.tag = name;
        rules.name = Text(text);
        rules.makeValue = InspectorRowFactory::CreateLambda(
            [weak = build.weak, number = build_, row, isTriggers](Allocator& allocator) noexcept {
                const SharedPtr<InputContextLayout> self = weak.Lock();
                return self ? self->MakeActionRules(allocator, number, row, isTriggers)
                            : MakeBlank(allocator);
            });
    };
    built = addField("Triggers", "triggers");
    if (built) {
        built = addField("Modifiers", "modifiers");
    }

    if (const input::InputAction* action = FindAction(place.action)) {
        if (!action->settings.triggers.IsEmpty()) {
            addRules("ActionTriggers", ActionTriggersText, true);
        }

        if (!action->settings.modifiers.IsEmpty()) {
            addRules("ActionModifiers", ActionModifiersText, false);
        }
    }

    if (built) {
        built = addField("SettingBehavior", "settingBehavior");
    }

    if (built) {
        built = addField("MappingSettings", "mappingSettings");
    }

    if (!built) {
        return built;
    }

    InspectorCustomGroup group;
    group.tag = tag.View();
    group.parent = parent;
    group.name = StoredInputKeyDisplayName(binding.key.View());
    // 키를 바꾸어도 다시 짓지 않으므로 검색은 지금 이름을 묻는다.
    group.currentName = Delegate<Text()>::CreateLambda(
        [weak = build.weak, number = build_, list = place.list, index = place.index]() noexcept {
            const SharedPtr<InputContextLayout> self = weak.Lock();
            return self && self->build_ == number
                       ? StoredInputKeyDisplayName(self->StoredKey(list, index))
                       : Text();
        });
    group.initiallyCollapsed = true;
    group.rows = Span<InspectorCustomRow>(rows, count);
    group.makeWholeRow = InspectorRowFactory::CreateLambda(
        [weak = build.weak, number = build_, row](Allocator& allocator) noexcept {
            const SharedPtr<InputContextLayout> self = weak.Lock();
            return self ? self->MakeRow(allocator, number, row) : MakeBlank(allocator);
        });
    return build.AddGroup(Move(group));
}

Result<void>
InputContextLayout::AddProfiles(Build& build,
                                Span<const input::InputProfileBindings> profiles) noexcept {
    const auto header = [&build, number = build_](Header kind, uint32 list) noexcept {
        return InspectorRowFactory::CreateLambda([weak = build.weak, number, kind,
                                                  list](Allocator& allocator) noexcept {
            const SharedPtr<InputContextLayout> self = weak.Lock();
            return self ? self->MakeHeader(allocator, number, kind, list) : MakeBlank(allocator);
        });
    };
    InspectorCustomGroup list;
    list.tag = ProfilesTag;
    list.name = Text(ProfilesText);
    list.expandOnBuild = build.reveal.profiles;
    list.makeWholeRow = header(Header::Profiles, 0);
    // 자리는 FixedGroups로 비워 두었다.
    if (auto added = build.layout.AddCustomGroup(MappingsCategory, Move(list)); !added) {
        return added;
    }

    for (uint32 profile = 0; profile < profiles.Size(); ++profile) {
        if (!build.HasRoom(1, 1)) {
            build.hidden += profiles[profile].bindings.Size() + 1;
            continue;
        }

        StringBuilder<TagInlineBytes> tag(allocator_);
        StringBuilder<TagInlineBytes> listTag(allocator_);
        StringBuilder<PathInlineBytes> path(allocator_);
        Result<void> built = tag.TryAppendFormat("Profile{}", profile);
        if (built) {
            built = listTag.TryAppendFormat("{}.Mappings", tag.View());
        }

        if (built) {
            built = path.TryAppendFormat("data.profileOverrides[{}].profile", profile);
        }

        if (!built) {
            return built;
        }

        InspectorCustomRow name;
        name.tag = "Name";
        name.field = path.View();
        InspectorCustomGroup group;
        group.tag = tag.View();
        group.parent = ProfilesTag;
        group.name = ProfileName(profile);
        group.currentName = Delegate<Text()>::CreateLambda(
            [weak = build.weak, number = build_, profile]() noexcept {
                const SharedPtr<InputContextLayout> self = weak.Lock();
                return self && self->build_ == number ? self->ProfileName(profile) : Text();
            });
        group.expandOnBuild = build.reveal.list && build.reveal.list.Value() == profile;
        group.rows = Span<InspectorCustomRow>(&name, 1);
        group.makeWholeRow = header(Header::Profile, profile);
        built = build.AddGroup(Move(group));
        if (built) {
            built = AddMappingList(build, profile, listTag.View(), tag.View(),
                                   profiles[profile].bindings.View());
        }

        if (!built) {
            return built;
        }
    }

    return Result<void>::Success();
}

Result<void> InputContextLayout::AddNoteRow(Build& build, Text&& text) noexcept {
    InspectorCustomRow row;
    row.tag = "Note";
    row.name = Move(text);
    auto kept = SharedPtr<Text>::TryMake(allocator_, row.name.Clone());
    if (!kept) {
        return Result<void>::Failure(kept.Error());
    }

    row.makeWholeRow = InspectorRowFactory::CreateLambda(
        [weak = build.weak, note = kept.Value()](Allocator& allocator) noexcept {
            const SharedPtr<InputContextLayout> self = weak.Lock();
            return self ? self->MakeNote(allocator, *note) : MakeBlank(allocator);
        });
    return build.layout.AddCustomRow(MappingsCategory, Move(row));
}

ElementResult InputContextLayout::MakeRow(Allocator& allocator, uint64 build, uint32 row) noexcept {
    if (build != build_ || row >= places_.Size() || !isStarted_) {
        return MakeBlank(allocator);
    }

    const InputMappingRowPlace place = places_[row];
    const WeakPtr<InputContextLayout> weak = WeakFromThis();
    auto content =
        place.isGroup ? MakeActionContent(allocator, place) : MakeKeyContent(allocator, place);
    if (!content) {
        return content;
    }

    // 줄은 자기 자리를 build와 번호로만 쥔다. 다시 지은 뒤의 동작은 버린다.
    using Action = void (*)(InputContextLayout&, const InputMappingRowPlace&) noexcept;
    const auto act = [weak, build, row](Action action) noexcept {
        return Delegate<void()>::CreateLambda([weak, build, row, action]() noexcept {
            const SharedPtr<InputContextLayout> self = weak.Lock();
            if (self && self->build_ == build && row < self->places_.Size()) {
                const InputMappingRowPlace at = self->places_[row];
                action(*self, at);
            }
        });
    };
    InputMappingRowArgs args{
        .owner = this,
        .place = place,
        .isReadOnly = !CanEdit(),
        .content = Move(content.Value()),
        .drop = Delegate<void(const InputMappingRowPlace&, InputDropSide)>::CreateLambda(
            [weak, build, row](const InputMappingRowPlace& moved, InputDropSide side) noexcept {
                const SharedPtr<InputContextLayout> self = weak.Lock();
                if (self && self->build_ == build && row < self->places_.Size()) {
                    const InputMappingRowPlace onto = self->places_[row];
                    self->Drop(moved, onto, side);
                }
            })};
    if (place.isGroup) {
        args.label = Delegate<Text()>::CreateLambda([weak, action = place.action]() noexcept {
            const SharedPtr<InputContextLayout> self = weak.Lock();
            return self ? self->ActionName(action) : Text();
        });
        args.add = act([](InputContextLayout& self, const InputMappingRowPlace& at) noexcept {
            self.AddMapping(at.list, at.action);
        });
        args.addToolTip = Text(AddKeyToolTipText);
        args.remove = act([](InputContextLayout& self, const InputMappingRowPlace& at) noexcept {
            self.RemoveGroup(at.list, at.action);
        });
        args.removeToolTip = Text(RemoveActionToolTipText);
    } else {
        args.label = Delegate<Text()>::CreateLambda(
            [weak, list = place.list, index = place.index]() noexcept {
                const SharedPtr<InputContextLayout> self = weak.Lock();
                return self ? StoredInputKeyDisplayName(self->StoredKey(list, index)) : Text();
            });
        args.remove = act([](InputContextLayout& self, const InputMappingRowPlace& at) noexcept {
            self.RemoveMapping(at.list, at.index);
        });
        args.removeToolTip = Text(RemoveKeyToolTipText);
    }

    auto made = InputMappingRow::Make(allocator, rowUi_, Move(args));
    return made ? ElementResult::Success(SharedPtr<ui::Element>(made.Value()))
                : ElementResult::Failure(made.Error());
}

ElementResult InputContextLayout::MakeActionContent(Allocator& allocator,
                                                    const InputMappingRowPlace& place) noexcept {
    const WeakPtr<InputContextLayout> weak = WeakFromThis();
    const uint64 build = build_;
    const Guid action = place.action;
    const uint32 list = place.list;
    auto chosen = Delegate<void(AssetId)>::TryCreateLambda(
        allocator, [weak, build, list, action](AssetId id) noexcept {
            const SharedPtr<InputContextLayout> self = weak.Lock();
            if (self && self->build_ == build) {
                self->ChangeAction(list, action, id);
            }
        });
    if (!chosen) {
        return ElementResult::Failure(chosen.Error());
    }

    auto box =
        InspectorAssetEntryBox::Make(allocator, rowUi_,
                                     {.allowedType = ObjectTypeIdOf<input::InputAction>(),
                                      .current = Delegate<AssetId()>::CreateLambda(
                                          [action]() noexcept { return AssetId{action}; }),
                                      .onChanged = Move(chosen.Value()),
                                      .enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
                                          const SharedPtr<InputContextLayout> self = weak.Lock();
                                          return self && self->CanEdit();
                                      })});
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    const Text problem = ActionNote(action);
    if (problem.IsEmpty()) {
        return ElementResult::Success(SharedPtr<ui::Element>(box.Value()));
    }

    auto note = MakeNote(allocator, problem);
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Vertical);
    if (!note || !column) {
        return ElementResult::Failure(note ? column.Error() : note.Error());
    }

    Result<void> added = column.Value()->TryAddSlot(box.Value(), {});
    if (added) {
        added = column.Value()->TryAddSlot(note.Value(), {});
    }

    return added ? ElementResult::Success(SharedPtr<ui::Element>(column.Value()))
                 : ElementResult::Failure(added.Error());
}

ElementResult InputContextLayout::MakeKeyContent(Allocator& allocator,
                                                 const InputMappingRowPlace& place) noexcept {
    auto box = SharedPtr<InputKeyBox>::TryMake(allocator, allocator);
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    Result<void> ready =
        box.Value()->Initialize({.shaper = rowUi_.shaper,
                                 .platform = rowUi_.platform,
                                 .fontSize = rowUi_.fontSize,
                                 .gamepads = args_.gamepads,
                                 .onChosen = Delegate<void(input::InputKey)>::CreateLambda(
                                     [weak = WeakFromThis(), build = build_, list = place.list,
                                      index = place.index](input::InputKey key) noexcept {
                                         const SharedPtr<InputContextLayout> self = weak.Lock();
                                         if (self && self->build_ == build) {
                                             self->ChangeKey(list, index, key);
                                         }
                                     })});
    if (ready) {
        ready = box.Value()->ShowKey(StoredKey(place.list, place.index));
    }

    if (ready) {
        ready = AddLiveCell({.key = box.Value(), .list = place.list, .index = place.index});
    }

    if (!ready) {
        return ElementResult::Failure(ready.Error());
    }

    box.Value()->SetEnabled(CanEdit());
    return ElementResult::Success(SharedPtr<ui::Element>(box.Value()));
}

ElementResult InputContextLayout::MakeHeader(Allocator& allocator, uint64 build, Header header,
                                             uint32 list) noexcept {
    if (build != build_ || !isStarted_) {
        return MakeBlank(allocator);
    }

    const bool isMappings = header == Header::Mappings;
    auto row =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    auto label = ui::MakePlainLabel(allocator, rowUi_.shaper,
                                    isMappings                   ? Text(MappingsText)
                                    : header == Header::Profiles ? Text(ProfilesText)
                                                                 : ProfileName(list),
                                    rowUi_.fontSize);
    if (!row || !label) {
        return ElementResult::Failure(row ? label.Error() : row.Error());
    }

    if (auto cut = ui::EnableEllipsis(*label.Value(), allocator, rowUi_.shaper, rowUi_.fontSize);
        !cut) {
        return ElementResult::Failure(cut.Error());
    }

    if (header == Header::Profile) {
        if (auto kept = AddLiveCell({.name = label.Value(), .list = list}); !kept) {
            return ElementResult::Failure(kept.Error());
        }
    }

    Result<void> added =
        row.Value()->TryAddSlot(label.Value(), {.rule = ui::StackSizeRule::Fill,
                                                .after = HeaderGap,
                                                .alignment = ui::StackAlignment::Center});
    using Action = void (*)(InputContextLayout&, uint32) noexcept;
    const auto addButton = [&](ui::VectorImageKey icon, const TextLiteral& toolTip, bool isEnabled,
                               Action action) noexcept -> Result<void> {
        auto button = ui::MakeIconButton(
            allocator, rowUi_.shaper, icon, Text(toolTip),
            Delegate<void()>::CreateLambda([weak = WeakFromThis(), build, list, action]() noexcept {
                const SharedPtr<InputContextLayout> self = weak.Lock();
                if (self && self->build_ == build) {
                    action(*self, list);
                }
            }));
        if (!button) {
            return Result<void>::Failure(button.Error());
        }

        button.Value()->SetEnabled(isEnabled && CanEdit());
        return row.Value()->TryAddSlot(
            button.Value(), {.after = HeaderGap, .alignment = ui::StackAlignment::Center});
    };
    if (added && isMappings) {
        const bool canAdd = CanAddMapping(list);
        added = addButton(
            ui::icons::PlusCircle, canAdd ? AddActionToolTipText : CannotAddToolTipText, canAdd,
            [](InputContextLayout& self, uint32 at) noexcept { self.AddMapping(at, {}); });
        if (added) {
            const Array<input::InputBinding>* mappings = Mappings(list);
            added = addButton(
                ui::icons::Delete, ClearToolTipText, mappings != nullptr && !mappings->IsEmpty(),
                [](InputContextLayout& self, uint32 at) noexcept { self.ClearMappings(at); });
        }
    } else if (added && header == Header::Profiles) {
        added = addButton(ui::icons::PlusCircle, AddProfileToolTipText, true,
                          [](InputContextLayout& self, uint32) noexcept { self.AddProfile(); });
        if (added) {
            const input::InputContext* context = Context();
            added =
                addButton(ui::icons::Delete, ClearProfilesToolTipText,
                          context != nullptr && !context->data.profileOverrides.IsEmpty(),
                          [](InputContextLayout& self, uint32) noexcept { self.ClearProfiles(); });
        }
    } else if (added) {
        added =
            addButton(ui::icons::Delete, RemoveProfileToolTipText, true,
                      [](InputContextLayout& self, uint32 at) noexcept { self.RemoveProfile(at); });
    }

    return added ? ElementResult::Success(SharedPtr<ui::Element>(row.Value()))
                 : ElementResult::Failure(added.Error());
}

ElementResult InputContextLayout::MakeActionRules(Allocator& allocator, uint64 build, uint32 row,
                                                  bool isTriggers) noexcept {
    if (build != build_ || row >= places_.Size()) {
        return MakeBlank(allocator);
    }

    const input::InputAction* action = FindAction(places_[row].action);
    if (action == nullptr) {
        return MakeBlank(allocator);
    }

    auto summary = isTriggers ? SummarizeInputTriggers(action->settings.triggers.View())
                              : SummarizeInputModifiers(action->settings.modifiers.View());
    if (!summary) {
        return ElementResult::Failure(summary.Error());
    }

    auto label = ui::MakePlainLabel(allocator, rowUi_.shaper, ui::BlankIfEmpty(summary.Value()),
                                    rowUi_.fontSize);
    if (!label) {
        return ElementResult::Failure(label.Error());
    }

    // 액션을 열어 고치는 값이라 이 창에서는 흐리게 보인다.
    label.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::ForegroundHeader));
    auto cut = ui::EnableEllipsis(*label.Value(), allocator, rowUi_.shaper, rowUi_.fontSize);
    return cut ? ElementResult::Success(SharedPtr<ui::Element>(label.Value()))
               : ElementResult::Failure(cut.Error());
}

ElementResult InputContextLayout::MakeNote(Allocator& allocator, const Text& text) noexcept {
    auto label = ui::MakePlainLabel(allocator, rowUi_.shaper, text, rowUi_.fontSize);
    if (!label) {
        return ElementResult::Failure(label.Error());
    }

    label.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Warning));
    auto cut = ui::EnableEllipsis(*label.Value(), allocator, rowUi_.shaper, rowUi_.fontSize);
    return cut ? ElementResult::Success(SharedPtr<ui::Element>(label.Value()))
               : ElementResult::Failure(cut.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
