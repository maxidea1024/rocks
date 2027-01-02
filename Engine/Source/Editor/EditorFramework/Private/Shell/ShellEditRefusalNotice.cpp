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

constexpr TextLiteral PlacedTransformRefusalText =
    Loc("EditorFramework.EditRefused.PlacedPrefabTransform",
        "The placement of the prefab instance sets this transform. Move the instance instead.");

constexpr TextLiteral PlacedIdentityRefusalText =
    Loc("EditorFramework.EditRefused.PlacedPrefabIdentity",
        "The prefab instance has its own name and folder. They cannot be changed on an actor "
        "inside it.");

constexpr TextLiteral PlacedReferenceRefusalText =
    Loc("EditorFramework.EditRefused.PlacedPrefabReference",
        "A prefab instance cannot refer to an object outside itself yet. The value was not "
        "changed.");

constexpr TextLiteral PlacedEventRefusalText =
    Loc("EditorFramework.EditRefused.PlacedPrefabEvent",
        "The level cannot save event bindings of a prefab instance yet.");

constexpr TextLiteral PlacedAttachmentRefusalText =
    Loc("EditorFramework.EditRefused.PlacedPrefabAttachment",
        "Only components inside one prefab instance can be attached to each other.");

constexpr TextLiteral PlacedRootRefusalText =
    Loc("EditorFramework.EditRefused.PlacedPrefabRoot",
        "This actor of the prefab instance has no root component. Add one in the prefab.");

constexpr TextLiteral ChildActorRefusalText =
    Loc("EditorFramework.EditRefused.ChildActor",
        "This actor is created by a child actor component and is not saved with the level. "
        "The value was not changed.");

// 사용자에게 알릴 까닭의 글이다. 알리지 않는 까닭이면 빈 Text다.
Text RefusalTextOf(CommandIssue issue) noexcept {
    switch (issue) {
    case CommandIssue::PlacedPrefab:
        return Text(PlacedPrefabRefusalText);
    case CommandIssue::PlacedPrefabTransform:
        return Text(PlacedTransformRefusalText);
    case CommandIssue::PlacedPrefabIdentity:
        return Text(PlacedIdentityRefusalText);
    case CommandIssue::PlacedPrefabReference:
        return Text(PlacedReferenceRefusalText);
    case CommandIssue::PlacedPrefabEvent:
        return Text(PlacedEventRefusalText);
    case CommandIssue::PlacedPrefabAttachment:
        return Text(PlacedAttachmentRefusalText);
    case CommandIssue::PlacedPrefabRoot:
        return Text(PlacedRootRefusalText);
    case CommandIssue::ChildActor:
        return Text(ChildActorRefusalText);
    default:
        return Text{};
    }
}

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
    Text text = RefusalTextOf(issue);
    if (text.IsEmpty()) {
        return;
    }

    if (const SharedPtr<ui::NotificationItem> shown = shown_.Lock();
        shown && !shown->IsFadingOut()) {
        shown->ExpireAndFadeout();
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = Move(text);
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
