#include "SimulationKeeping.h"

#include "../LevelEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/String.h>
#include <EditorBackend/Documents/EditDocumentGate.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorWorldSource.h>
#include <EditorBackend/WorldEditing/SimulationChanges.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <LevelEditor/LevelEditorIds.h>
#include <Localization/Loc.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <World/Actor.generated.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

// 알림 글이다(UE KeepSimulationChanges_*Notification — 하나일 때는 단수로 쓴다).
constexpr TextLiteral SimulationKeptOneText =
    Loc("LevelEditor.KeepSimulationChanges.ActorUpdated",
        "Saved state for {Actor} ({Count, plural, one {# property} other {# properties}})");
constexpr TextLiteral SimulationKeptManyText =
    Loc("LevelEditor.KeepSimulationChanges.ActorsUpdated",
        "Saved state for {Actors} actors ({Count, plural, one {# property} other {# properties}})");
constexpr TextLiteral SimulationKeptNoneText =
    Loc("LevelEditor.KeepSimulationChanges.NothingUpdated", "No properties were copied");
constexpr TextLiteral SimulationPlacedText =
    Loc("LevelEditor.KeepSimulationChanges.PlacedPrefabs",
        "{Count, plural, one {# actor belongs} other {# actors belong}} to a prefab instance and "
        "cannot be edited in the level yet");

constexpr TextLiteral SimulationUnevenText =
    Loc("LevelEditor.KeepSimulationChanges.UnevenPrefabs",
        "{Count, plural, one {# prefab instance was} other {# prefab instances were}} not moved "
        "because the actors inside moved apart");

// 알림 시간이다(초 — UE OnKeepSimulationChanges).
constexpr float SimulationKeptFadeIn = 0.25f;
constexpr float SimulationKeptFadeOut = 1.0f;
constexpr float SimulationKeptExpire = 1.0f;
constexpr float SimulationPlacedExpire = 8.0f;

// Outliner가 보이는 이름과 같다(label이 비면 형 이름 — OutlinerModel).
Text SimulationActorName(World& world, ObjectHandle actor) noexcept {
    Text name;
    (void)world.With<Actor>(actor, [&name](Actor& value) noexcept {
        if (!value.Label().IsEmpty()) {
            name = Text::FromValue(value.Label());
        }
    });
    if (!name.IsEmpty()) {
        return name;
    }

    if (auto lease = world.Objects().AcquireType(world.Access(), actor)) {
        const auto& schema = lease.Value().Schema();
        const Span<const char> type = schema.toolName.IsEmpty() ? schema.name : schema.toolName;
        name = Text::FromValue(StringView(type.Data(), type.Size()));
    }

    return name;
}

void NotifySimulationChanges(EditorNotifications* notifications, Allocator& allocator,
                             World& edited, const SimulationChanges& changes) noexcept {
    if (notifications == nullptr) {
        Log::Info(LogLevelEditor,
                  "Kept the changes of the running game ({Actors} actors, {Count} properties)",
                  changes.actors, changes.properties);
        return;
    }

    ui::NotificationInfo info(allocator);
    info.text = SimulationChangesText(changes, SimulationActorName(edited, changes.firstActor));
    if (changes.placedPrefabs != 0) {
        info.subText = Text::Format(SimulationPlacedText,
                                    {{"Count", static_cast<int64>(changes.placedPrefabs)}});
    } else if (changes.unevenPrefabs != 0) {
        info.subText = Text::Format(SimulationUnevenText,
                                    {{"Count", static_cast<int64>(changes.unevenPrefabs)}});
    }

    info.fadeInDuration = SimulationKeptFadeIn;
    info.fadeOutDuration = SimulationKeptFadeOut;
    // 까닭이 있으면 읽을 시간을 더 준다.
    info.expireDuration = info.subText.IsEmpty() ? SimulationKeptExpire : SimulationPlacedExpire;
    // 알림을 띄우지 못하면 알림 서비스가 Warning을 남긴다.
    if (auto added = notifications->Add(Move(info))) {
        added.Value()->SetCompletionState(changes.properties != 0
                                              ? ui::NotificationCompletionState::Success
                                              : ui::NotificationCompletionState::Fail);
    }
}

// 게임의 값을 지금 읽을 수 있는지다. 게임 프레임 가운데(스크립트가 멈춘 동안)에는 읽지 않는다.
// 옮기는 일은 편집 World의 명령이므로 문을 잡지 않고 열리는지만 본다.
bool IsGameReadable(EditorWorldSource& shown) noexcept {
    EditDocumentGate* const gate = shown.Document()->Gate();
    if (gate == nullptr) {
        return true;
    }

    if (!gate->Enter()) {
        return false;
    }

    gate->Leave();
    return true;
}

} // namespace

bool OffersSimulationChanges(const EditorWorldSource& shown,
                             const EditorWorldSource& edited) noexcept {
    const World* const game = shown.GetWorld();
    const WorldDocument* const document = shown.Document();
    return game != nullptr && game->Kind() == WorldKind::Tryout && document != nullptr &&
           document->Selection().Count() != 0 && edited.Document() != nullptr &&
           edited.GetWorld() != nullptr;
}

Text SimulationChangesText(const SimulationChanges& changes, const Text& actor) noexcept {
    if (changes.properties == 0) {
        return Text(SimulationKeptNoneText);
    }

    const auto count = static_cast<int64>(changes.properties);
    if (changes.actors > 1) {
        return Text::Format(SimulationKeptManyText,
                            {{"Actors", static_cast<int64>(changes.actors)}, {"Count", count}});
    }

    return Text::Format(SimulationKeptOneText, {{"Actor", actor}, {"Count", count}});
}

Result<void> MapKeepSimulationCommand(ui::CommandList& list, Allocator& allocator,
                                      EditorWorldSource& shown, EditorWorldSource& edited,
                                      EditorNotifications* notifications) noexcept {
    return list.Map(
        LevelEditorKeepSimulationChangesCommand,
        {.execute = Delegate<void()>::CreateLambda([&allocator, &shown, &edited,
                                                    notifications]() noexcept {
             if (!OffersSimulationChanges(shown, edited) || !IsGameReadable(shown)) {
                 return;
             }

             auto kept = KeepSimulationChanges(allocator, *edited.Document(), *shown.GetWorld(),
                                               shown.Document()->Selection().Elements());
             if (!kept) {
                 Log::Warning(LogLevelEditor,
                              "The changes of the running game could not be kept ({Error})",
                              ErrorCodeName(kept.Error()));
                 return;
             }

             NotifySimulationChanges(notifications, allocator, *edited.GetWorld(), kept.Value());
         }),
         .canExecute = Delegate<bool()>::CreateLambda([&allocator, &shown, &edited]() noexcept {
             return OffersSimulationChanges(shown, edited) && IsGameReadable(shown) &&
                    HasSimulationChanges(allocator, *edited.Document(), *shown.GetWorld(),
                                         shown.Document()->Selection().Elements());
         })});
}

} // namespace rocks::editor
