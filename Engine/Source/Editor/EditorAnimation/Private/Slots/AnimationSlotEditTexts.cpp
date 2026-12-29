#include "AnimationSlotEditTexts.h"

#include "../AssetName.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <Object/AssetId.h>

#include <Base/InitializerList.h>

namespace rocks::editor {

namespace animation_slot_edit_texts {

// 물음에 이름을 적을 에셋의 수다. 나머지는 수만 적는다.
constexpr usize MaximumNames = 5;

constexpr TextLiteral BadNameText = Loc("AnimationSlots.Problem.BadName", "Enter a valid name");
constexpr TextLiteral TakenText = Loc("AnimationSlots.Problem.NameTaken",
                                      "A slot or slot group already has this name. Uppercase and "
                                      "lowercase letters are treated as the same.");
constexpr TextLiteral MissingText =
    Loc("AnimationSlots.Problem.Missing", "The slot or slot group no longer exists");
constexpr TextLiteral ReadOnlyText =
    Loc("AnimationSlots.Problem.ReadOnly", "The skeleton, or this slot, cannot be changed");
constexpr TextLiteral OtherProblemText =
    Loc("AnimationSlots.Problem.Other", "The slots could not be checked or changed ({Error})");

constexpr TextLiteral RenameBlockedText =
    Loc("AnimationSlots.Blocked.Rename", "Slot {Name} is in use and cannot be renamed.");
constexpr TextLiteral DeleteBlockedText =
    Loc("AnimationSlots.Blocked.Delete", "Slot {Name} is in use and cannot be deleted.");
constexpr TextLiteral DeleteGroupBlockedText =
    Loc("AnimationSlots.Blocked.DeleteGroup",
        "Slot group {Name} has slots that are in use and cannot be deleted.");

constexpr TextLiteral RenameQuestion =
    Loc("AnimationSlots.Ask.Rename", "Rename slot {Name} to {NewName}?");
constexpr TextLiteral DeleteQuestion = Loc("AnimationSlots.Ask.Delete", "Delete slot {Name}?");
constexpr TextLiteral DeleteGroupQuestion =
    Loc("AnimationSlots.Ask.DeleteGroup", "Delete slot group {Name} and its slots?");
constexpr TextLiteral MoveQuestion =
    Loc("AnimationSlots.Ask.Move", "Move slot {Name} to slot group {Group}?");

constexpr TextLiteral SplitText =
    Loc("AnimationSlots.Ask.Split",
        "{Count, plural, one {# animation composition} other {# animation compositions}} will use "
        "slots of more than one group and cannot be played until this is fixed: {Assets}");
constexpr TextLiteral LevelsText = Loc(
    "AnimationSlots.Ask.Levels",
    "{Count, plural, one {# level has} other {# levels have}} slot layers that use the slots to "
    "be removed, possibly for another skeleton: {Assets}");
constexpr TextLiteral PrefabsText = Loc(
    "AnimationSlots.Ask.Prefabs",
    "{Count, plural, one {# prefab has} other {# prefabs have}} slot layers that use the slots to "
    "be removed, possibly for another skeleton: {Assets}");
constexpr TextLiteral UncheckedAssetsText =
    Loc("AnimationSlots.Ask.UncheckedAssets",
        "{Count, plural, one {# animation asset} other {# animation assets}} could not be checked: "
        "{Assets}");
constexpr TextLiteral UncheckedLevelsText =
    Loc("AnimationSlots.Ask.UncheckedLevels",
        "Slot layers could not be checked in {Count, plural, one {# level} other {# levels}}.");
constexpr TextLiteral UncheckedPrefabsText =
    Loc("AnimationSlots.Ask.UncheckedPrefabs",
        "Slot layers could not be checked in {Count, plural, one {# prefab} other {# prefabs}}.");
constexpr TextLiteral UncheckedFilesText =
    Loc("AnimationSlots.Ask.UncheckedFiles",
        "{Count, plural, one {# asset file} other {# asset files}} could not be read.");
constexpr TextLiteral LimitsText =
    Loc("AnimationSlots.Ask.Limits",
        "Levels and prefabs are checked as they were last saved. Slot names in game code are "
        "not checked.");
constexpr TextLiteral ParagraphsText = Loc("AnimationSlots.Ask.Paragraphs", "{First}\n\n{Second}");
constexpr TextLiteral ListText = Loc("AnimationSlots.Ask.List", "{First}, {Second}",
                                     {.note = "Joins the names of assets in a list."});
constexpr TextLiteral MoreText =
    Loc("AnimationSlots.Ask.More", "{Names}, and {Count} more",
        {.note = "The names of some assets and the number of the remaining ones."});

constexpr TextLiteral UnknownAssetText = Loc("AnimationSlots.Ask.UnknownAsset", "(unknown asset)");

void AddParagraph(Text& text, Text&& next) noexcept {
    text = text.IsEmpty()
               ? Move(next)
               : Text::Format(ParagraphsText, {{"First", Move(text)}, {"Second", Move(next)}});
}

// 앞의 몇 개의 이름을 늘어놓는다. 이름을 읽을 수 없는 에셋도 수에 든다.
Text NamesOf(EditorPackageSet& packages, Span<const AssetId> assets,
             Allocator& allocator) noexcept {
    Text names;
    const usize shown = math::Min(assets.Size(), MaximumNames);
    for (usize index = 0; index < shown; ++index) {
        String name(allocator);
        Text next = ReadAssetName(packages, assets[index], name, allocator)
                        ? Text::FromValue(name.View())
                        : Text(UnknownAssetText);
        names = names.IsEmpty()
                    ? Move(next)
                    : Text::Format(ListText, {{"First", Move(names)}, {"Second", Move(next)}});
    }

    return assets.Size() == shown
               ? Move(names)
               : Text::Format(MoreText, {{"Names", Move(names)},
                                         {"Count", static_cast<int64>(assets.Size() - shown)}});
}

Text Counted(const TextLiteral& pattern, EditorPackageSet& packages, Span<const AssetId> assets,
             Allocator& allocator) noexcept {
    return Text::Format(pattern, {{"Count", static_cast<int64>(assets.Size())},
                                  {"Assets", NamesOf(packages, assets, allocator)}});
}

Text ActionQuestion(EditorPackageSet& packages, const AnimationSlotEdit& edit) noexcept {
    Text name = ReadNameText(packages, edit.item);
    switch (edit.kind) {
    case AnimationSlotEditKind::RenameSlot:
        return Text::Format(RenameQuestion,
                            {{"Name", Move(name)}, {"NewName", ReadNameText(packages, edit.name)}});
    case AnimationSlotEditKind::MoveSlot:
        return Text::Format(MoveQuestion,
                            {{"Name", Move(name)}, {"Group", ReadNameText(packages, edit.target)}});
    case AnimationSlotEditKind::RemoveGroup:
        return Text::Format(DeleteGroupQuestion, {{"Name", Move(name)}});
    case AnimationSlotEditKind::AddGroup:
    case AnimationSlotEditKind::AddSlot:
    case AnimationSlotEditKind::RemoveSlot:
        break;
    }

    return Text::Format(DeleteQuestion, {{"Name", Move(name)}});
}

bool HaveSameAssets(Span<const AssetId> left, Span<const AssetId> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    // 에셋마다 한 번만 들어 있다.
    for (const AssetId asset : left) {
        bool isFound = false;
        for (usize index = 0; !isFound && index < right.Size(); ++index) {
            isFound = right[index] == asset;
        }

        if (!isFound) {
            return false;
        }
    }

    return true;
}

} // namespace animation_slot_edit_texts

Text AnimationSlotEditProblem(ErrorCode error) noexcept {
    using namespace animation_slot_edit_texts;
    switch (error) {
    case ErrorCode::InvalidArgument:
        return Text(BadNameText);
    case ErrorCode::AlreadyExists:
        return Text(TakenText);
    case ErrorCode::NotFound:
        return Text(MissingText);
    case ErrorCode::PermissionDenied:
        return Text(ReadOnlyText);
    default:
        return Text::Format(OtherProblemText, {{"Error", Text::FromValue(ErrorCodeName(error))}});
    }
}

Text AnimationSlotBlockedText(EditorPackageSet& packages, const AnimationSlotEdit& edit) noexcept {
    using namespace animation_slot_edit_texts;
    const TextLiteral& pattern = edit.kind == AnimationSlotEditKind::RenameSlot ? RenameBlockedText
                                 : edit.kind == AnimationSlotEditKind::RemoveGroup
                                     ? DeleteGroupBlockedText
                                     : DeleteBlockedText;
    return Text::Format(pattern, {{"Name", ReadNameText(packages, edit.item)}});
}

Text AnimationSlotEditQuestion(EditorPackageSet& packages, const AnimationSlotEdit& edit,
                               const AnimationSlotUses& uses, Allocator& allocator) noexcept {
    using namespace animation_slot_edit_texts;
    Text text;
    if (!uses.splitCompositions.IsEmpty()) {
        AddParagraph(text, Counted(SplitText, packages, uses.splitCompositions.View(), allocator));
    }

    if (!uses.levels.IsEmpty()) {
        AddParagraph(text, Counted(LevelsText, packages, uses.levels.View(), allocator));
    }

    if (!uses.prefabs.IsEmpty()) {
        AddParagraph(text, Counted(PrefabsText, packages, uses.prefabs.View(), allocator));
    }

    if (!uses.uncheckedAssets.IsEmpty()) {
        AddParagraph(
            text, Counted(UncheckedAssetsText, packages, uses.uncheckedAssets.View(), allocator));
    }

    if (uses.uncheckedLevels != 0) {
        AddParagraph(text, Text::Format(UncheckedLevelsText,
                                        {{"Count", static_cast<int64>(uses.uncheckedLevels)}}));
    }

    if (uses.uncheckedPrefabs != 0) {
        AddParagraph(text, Text::Format(UncheckedPrefabsText,
                                        {{"Count", static_cast<int64>(uses.uncheckedPrefabs)}}));
    }

    if (uses.uncheckedFiles != 0) {
        AddParagraph(text, Text::Format(UncheckedFilesText,
                                        {{"Count", static_cast<int64>(uses.uncheckedFiles)}}));
    }

    if (text.IsEmpty()) {
        return text;
    }

    // 레벨과 prefab과 코드는 슬롯이 없어질 때만 뜻이 있다.
    bool isLost = false;
    for (const AnimationSlotChange& change : uses.changes) {
        isLost = isLost || change.isLost;
    }

    if (isLost) {
        AddParagraph(text, Text(LimitsText));
    }

    AddParagraph(text, ActionQuestion(packages, edit));
    return text;
}

bool AreSameAnimationSlotUses(const AnimationSlotUses& left,
                              const AnimationSlotUses& right) noexcept {
    using namespace animation_slot_edit_texts;
    if (left.changes.Size() != right.changes.Size() || left.users.Size() != right.users.Size() ||
        left.uncheckedLevels != right.uncheckedLevels ||
        left.uncheckedPrefabs != right.uncheckedPrefabs ||
        left.uncheckedFiles != right.uncheckedFiles) {
        return false;
    }

    for (usize index = 0; index < left.changes.Size(); ++index) {
        const AnimationSlotChange& before = left.changes[index];
        const AnimationSlotChange& after = right.changes[index];
        if (!(before.slot == after.slot) || !(before.from == after.from) ||
            !(before.to == after.to) || before.isLost != after.isLost) {
            return false;
        }
    }

    return HaveSameAssets(left.splitCompositions.View(), right.splitCompositions.View()) &&
           HaveSameAssets(left.uncheckedAssets.View(), right.uncheckedAssets.View()) &&
           HaveSameAssets(left.levels.View(), right.levels.View()) &&
           HaveSameAssets(left.prefabs.View(), right.prefabs.View());
}

} // namespace rocks::editor
