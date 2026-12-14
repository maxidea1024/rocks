#include "AssetBrowserDropVerdict.h"

#include "../AssetBrowserPathLeaf.h"
#include "../Model/AssetBrowserModel.h"
#include "AssetBrowserActions.h"

#include <Localization/Loc.h>

// Asset Browser 끌어 놓기 판정이다(Docs/Design/RocksStrata 36장 36.3절 21).
namespace rocks::editor {

namespace {

// UE DragDropHandler.cpp ValidateGenericDragEvent 문구다.
constexpr TextLiteral DropOntoSelfText =
    Loc("AssetBrowser.Drop.OntoSelf", "Cannot move or copy a folder onto itself");
constexpr TextLiteral DropNothingText =
    Loc("AssetBrowser.Drop.Nothing", "Cannot move or copy to this folder");
constexpr TextLiteral DropMoveOrCopyText = Loc("AssetBrowser.Drop.MoveOrCopy", "Move or copy");
constexpr TextLiteral DropCopyText = Loc("AssetBrowser.Drop.Copy", "Copy");
constexpr TextLiteral DropMoveText = Loc("AssetBrowser.Drop.Move", "Move");
constexpr TextLiteral DropOneText = Loc("AssetBrowser.Drop.One", "{Action} ''{Name}''");
constexpr TextLiteral DropManyText =
    Loc("AssetBrowser.Drop.Many",
        "{Action} ''{Name}'' and {Count, plural, one {# other} other {# others}}");
constexpr TextLiteral DropIgnoredText =
    Loc("AssetBrowser.Drop.Ignored",
        "{Message}\n\n{Count, plural, one {# item} other {# items}} will be ignored as they "
        "cannot be moved or copied");

} // namespace

AssetBrowserDropVerdict AssetBrowserDropVerdict::Judge(const AssetBrowserModel& model,
                                                       Span<const StringView> paths,
                                                       uint32 targetFolder) noexcept {
    AssetBrowserDropVerdict verdict;
    const AssetBrowserFolder* target = model.Folder(targetFolder);
    if (paths.IsEmpty() || target == nullptr) {
        verdict.hint = Text(DropNothingText);
        return verdict;
    }

    if (paths.Size() == 1 && model.FindViewKeyByPath(paths[0]) == target->viewKey) {
        verdict.hint = Text(DropOntoSelfText);
        return verdict;
    }

    for (const StringView path : paths) {
        const bool move = AssetBrowserActions::CanMoveItem(model, path, targetFolder);
        const bool copy = AssetBrowserActions::CanCopyItem(model, path, targetFolder);
        verdict.move = verdict.move || move;
        verdict.copy = verdict.copy || copy;
        verdict.valid += move || copy ? 1 : 0;
    }

    if (verdict.valid == 0) {
        verdict.hint = Text(DropNothingText);
        return verdict;
    }

    verdict.accepted = true;
    const Text action = Text(verdict.move && verdict.copy ? DropMoveOrCopyText
                             : verdict.copy               ? DropCopyText
                                                          : DropMoveText);
    const Text name = Text::FromValue(AssetBrowserPathLeaf(paths[0]));
    Text message =
        verdict.valid > 1
            ? Text::Format(DropManyText, {{"Action", action},
                                          {"Name", name},
                                          {"Count", static_cast<int64>(paths.Size() - 1)}})
            : Text::Format(DropOneText, {{"Action", action}, {"Name", name}});
    if (verdict.valid < paths.Size()) {
        verdict.hint = Text::Format(
            DropIgnoredText,
            {{"Message", message}, {"Count", static_cast<int64>(paths.Size() - verdict.valid)}});
    } else {
        verdict.hint = Move(message);
    }

    return verdict;
}

Result<void> AssetBrowserDropVerdict::Filter(const AssetBrowserModel& model,
                                             Span<const StringView> paths, uint32 targetFolder,
                                             bool copy, Array<StringView>& allowed,
                                             Array<StringView>& skipped) noexcept {
    allowed.Clear();
    skipped.Clear();
    const bool known = model.Folder(targetFolder) != nullptr;
    for (const StringView path : paths) {
        const bool ok =
            known && (copy ? AssetBrowserActions::CanCopyItem(model, path, targetFolder)
                           : AssetBrowserActions::CanMoveItem(model, path, targetFolder));
        if (auto pushed = ok ? allowed.TryPushBack(path) : skipped.TryPushBack(path); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
