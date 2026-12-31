#include "LevelDuplicationNotice.h"

#include "../LevelEditorLog.h"
#include "../LevelScript/LevelScriptActorName.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <Localization/Loc.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks::editor {

namespace level_duplication_notice_file {

namespace {

// 까닭을 읽을 시간(초)이다.
constexpr float DuplicationNoticeSeconds = 8.0f;

constexpr TextLiteral PartText =
    Loc("LevelEditor.Duplicate.Part",
        "{Actor} cannot be duplicated on its own. Duplicate {Owner} instead.",
        {.note = "Actor is a part of Owner, for example a region of a terrain."});
constexpr TextLiteral ClassText =
    Loc("LevelEditor.Duplicate.Class", "{Actor} cannot be duplicated.");
constexpr TextLiteral PrefabText =
    Loc("LevelEditor.Duplicate.Prefab",
        "{Actor} belongs to a prefab instance and cannot be duplicated.");
constexpr TextLiteral TransientText =
    Loc("LevelEditor.Duplicate.Transient",
        "{Actor} is not saved with the level and cannot be duplicated.");
constexpr TextLiteral ManyText =
    Loc("LevelEditor.Duplicate.Many",
        "{Count, plural, one {# actor was} other {# actors were}} not duplicated");
constexpr TextLiteral FailedText =
    Loc("LevelEditor.Duplicate.Failed", "The selection could not be duplicated.");

StringView RefusalReason(ActorDuplicateRefusal reason) noexcept {
    switch (reason) {
    case ActorDuplicateRefusal::ClassRefuses:
        return "it cannot be duplicated on its own";
    case ActorDuplicateRefusal::PrefabInstance:
        return "it belongs to a prefab instance";
    case ActorDuplicateRefusal::Transient:
        return "it is not saved with the level";
    case ActorDuplicateRefusal::None:
        break;
    }

    return "";
}

Text ActorNameText(Allocator& allocator, World& world, ObjectHandle actor) noexcept {
    String name(allocator);
    (void)ReadActorName(world, actor, name);
    return Text::FromValue(name.View());
}

Text RefusedText(Allocator& allocator, World& world,
                 const ActorDuplicateRefused& refused) noexcept {
    const Text actor = ActorNameText(allocator, world, refused.actor);
    switch (refused.reason) {
    case ActorDuplicateRefusal::PrefabInstance:
        return Text::Format(PrefabText, {{"Actor", actor}});
    case ActorDuplicateRefusal::Transient:
        return Text::Format(TransientText, {{"Actor", actor}});
    case ActorDuplicateRefusal::ClassRefuses:
    case ActorDuplicateRefusal::None:
        break;
    }

    auto owner = world.With<Actor>(refused.actor,
                                   [](Actor& value) noexcept { return value.OutlinerParent(); });
    if (owner && world.HasActor(owner.Value())) {
        return Text::Format(PartText, {{"Actor", actor},
                                       {"Owner", ActorNameText(allocator, world, owner.Value())}});
    }

    return Text::Format(ClassText, {{"Actor", actor}});
}

} // namespace

} // namespace level_duplication_notice_file

using namespace level_duplication_notice_file;

Text DuplicationRefusedText(Allocator& allocator, World& world,
                            Span<const ActorDuplicateRefused> refused) noexcept {
    if (refused.IsEmpty()) {
        return Text();
    }

    return refused.Size() == 1
               ? RefusedText(allocator, world, refused[0])
               : Text::Format(ManyText, {{"Count", static_cast<int64>(refused.Size())}});
}

void NotifyDuplication(EditorNotifications* notifications, Allocator& allocator, World& world,
                       const CommandResult& result,
                       Span<const ActorDuplicateRefused> refused) noexcept {
    for (const ActorDuplicateRefused& entry : refused) {
        String name(allocator);
        (void)ReadActorName(world, entry.actor, name);
        Log::Warning(LogLevelEditor, "Actor {Name} (#{Slot}) was not duplicated: {Reason}",
                     name.View(), entry.actor.slot, RefusalReason(entry.reason));
    }

    // 복제할 것이 남지 않은 거부는 위의 까닭이 말한다.
    const bool failed =
        !result.IsSuccess() && !(result.issue == CommandIssue::NoTargets && !refused.IsEmpty());
    if (failed) {
        Log::Warning(LogLevelEditor,
                     "The selection could not be duplicated ({Status}, {Issue}, {Error})",
                     CommandStatusName(result.status), CommandIssueName(result.issue),
                     ErrorCodeName(result.error));
    }

    if (notifications == nullptr || (!failed && refused.IsEmpty())) {
        return;
    }

    ui::NotificationInfo info(allocator);
    info.text = failed ? Text(FailedText) : DuplicationRefusedText(allocator, world, refused);
    info.defaultState = ui::NotificationCompletionState::Fail;
    info.expireDuration = DuplicationNoticeSeconds;
    if ((failed || refused.Size() > 1) && notifications->HasShowLog()) {
        (void)notifications->AddShowLogLink(info);
    }

    // 알림을 띄우지 못하면 알림 서비스가 Warning을 남긴다.
    (void)notifications->Add(Move(info));
}

} // namespace rocks::editor
