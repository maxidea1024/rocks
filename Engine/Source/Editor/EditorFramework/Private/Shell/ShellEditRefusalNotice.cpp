#include "ShellEditRefusalNotice.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <Localization/Loc.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <UiFramework/Notifications/NotificationItem.h>

namespace rocks::editor {

namespace {

// 까닭을 읽을 시간(초)이다.
constexpr float EditRefusalSeconds = 8.0f;

constexpr TextLiteral PlacedPrefabRefusalText =
    Loc("EditorFramework.EditRefused.PlacedPrefab",
        "This actor belongs to a prefab instance. It cannot be edited in the level yet.");

} // namespace

ShellEditRefusalNotice::ShellEditRefusalNotice(Allocator& allocator, EditorLevelSession& levels,
                                               EditorNotifications& notifications) noexcept
    : allocator_(allocator), levels_(levels), notifications_(notifications) {
}

ShellEditRefusalNotice::~ShellEditRefusalNotice() {
    Leave();
    if (listening_) {
        levels_.RemoveListener(*this);
    }
}

Result<void> ShellEditRefusalNotice::Start() noexcept {
    if (auto added = levels_.AddListener(*this); !added) {
        return added;
    }

    listening_ = true;
    return Follow();
}

void ShellEditRefusalNotice::OnLevelChanged(EditorLevelSession&) noexcept {
    if (auto followed = Follow(); !followed) {
        Log::Warning(LogEditorFramework,
                     "Refused edits of this level will not show a notification ({Error})",
                     ErrorCodeName(followed.Error()));
    }
}

void ShellEditRefusalNotice::OnLevelClosing(EditorLevelSession&) noexcept {
    Leave();
}

void ShellEditRefusalNotice::OnRevisionChanged(const EditDocument&, uint64) noexcept {
}

void ShellEditRefusalNotice::OnEditRefused(const EditDocument&, CommandIssue issue) noexcept {
    if (issue != CommandIssue::PlacedPrefab) {
        return;
    }

    if (const SharedPtr<ui::NotificationItem> shown = shown_.Lock();
        shown && !shown->IsFadingOut()) {
        shown->ExpireAndFadeout();
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = Text(PlacedPrefabRefusalText);
    info.defaultState = ui::NotificationCompletionState::Fail;
    info.expireDuration = EditRefusalSeconds;
    // 띄우지 못하면 알림 서비스가 Warning을 남긴다.
    if (auto added = notifications_.Add(Move(info))) {
        shown_ = added.Value();
    }
}

Result<void> ShellEditRefusalNotice::Follow() noexcept {
    Leave();
    WorldDocument* document = levels_.Document();
    if (document == nullptr) {
        return Result<void>::Success();
    }

    if (auto added = document->AddListener(*this); !added) {
        return added;
    }

    document_ = document;
    return Result<void>::Success();
}

void ShellEditRefusalNotice::Leave() noexcept {
    if (document_ != nullptr) {
        document_->RemoveListener(*this);
        document_ = nullptr;
    }
}

} // namespace rocks::editor
