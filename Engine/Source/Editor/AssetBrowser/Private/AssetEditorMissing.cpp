#include "AssetEditorMissing.h"

#include "AssetBrowserLog.h"
#include "AssetBrowserPathLeaf.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/MissingPluginText.h>
#include <Localization/Loc.h>
#include <UiFramework/Notifications/NotificationInfo.h>

// 편집기가 없는 까닭 글과 알림이다.
namespace rocks::editor {

namespace {

constexpr TextLiteral NotEditableText =
    Loc("AssetBrowser.Open.NotEditable", "A {Type} does not support being edited!");
constexpr TextLiteral NoEditorText =
    Loc("AssetBrowser.Open.NoEditor", "No editor is available for {Asset}.");

} // namespace

Text AssetEditorMissingText(EditorAssetSession& session, const AssetKindRegistry* kinds,
                            TypeId type, StringView path) noexcept {
    const Text asset = Text::FromValue(AssetBrowserPathLeaf(path));
    if (const auto owner = session.FindPluginType(type); owner.HasValue()) {
        return MissingPluginText(asset, *owner, session.ProjectFile());
    }

    if (const AssetKindDesc* kind = kinds != nullptr ? kinds->Find(type) : nullptr) {
        return Text::Format(NotEditableText, {{"Type", kind->displayName.Clone()}});
    }

    return Text::Format(NoEditorText, {{"Asset", asset.Clone()}});
}

void NotifyAssetEditorMissing(Allocator& allocator, EditorNotifications* notifications,
                              Text&& reason, StringView path) noexcept {
    if (notifications == nullptr) {
        Log::Warning(LogAssetBrowser, "No editor is available for '{Path}'", path);
        return;
    }

    ui::NotificationInfo info(allocator);
    info.text = Move(reason);
    info.defaultState = ui::NotificationCompletionState::Fail;
    // 더하지 못하면 알림 목록이 글과 함께 로그에 남긴다.
    (void)notifications->Add(Move(info));
}

} // namespace rocks::editor
