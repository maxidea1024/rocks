#include "InspectorSideEffectNotice.h"

#include <Core/Text/String.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/WorldEditing/ComponentActions.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral OneMobilityText =
    Loc("Inspector.Mobility.OneMore", "Caused 1 component to also change Mobility");
constexpr TextLiteral SeveralMobilityText =
    Loc("Inspector.Mobility.Several", "Caused {Count} other components to also change Mobility");
constexpr TextLiteral OneDetachedText =
    Loc("Inspector.Mobility.Detached",
        "Caused {Child} to be detached from its parent {Parent} because it does not allow to be "
        "static");
constexpr TextLiteral SeveralDetachedText =
    Loc("Inspector.Mobility.DetachedSeveral",
        "Caused {Count} components to be detached from parents that do not allow to be static");

void Show(Allocator& allocator, EditorNotifications& notifications, Text&& text) noexcept {
    ui::NotificationInfo info(allocator);
    info.text = Move(text);
    (void)notifications.Add(Move(info));
}

// component의 이름이다(읽지 못하면 빈 글).
Text NameOf(Allocator& allocator, World& world, ObjectHandle component) noexcept {
    String name(allocator);
    return ComponentActions::NameOf(world, component, name) ? Text::FromValue(name.View()) : Text{};
}

} // namespace

void NotifySideEffects(Allocator& allocator, EditorNotifications* notifications,
                       EditDocument& document, const CommandResult& result) noexcept {
    WorldDocument* world = document.AsWorldDocument();
    if (notifications == nullptr || world == nullptr || !result.IsSuccess()) {
        return;
    }

    const CommandSideEffects& effects = result.sideEffects;
    if (effects.mobilityChanges != 0) {
        Show(allocator, *notifications,
             effects.mobilityChanges == 1
                 ? Text(OneMobilityText)
                 : Text::Format(SeveralMobilityText,
                                {{"Count", static_cast<int64>(effects.mobilityChanges)}}));
    }

    if (effects.detachedCount == 1) {
        World& level = world->GetWorld();
        Show(allocator, *notifications,
             Text::Format(OneDetachedText,
                          {{"Child", NameOf(allocator, level, effects.detached)},
                           {"Parent", NameOf(allocator, level, effects.detachedFrom)}}));
    } else if (effects.detachedCount > 1) {
        Show(allocator, *notifications,
             Text::Format(SeveralDetachedText,
                          {{"Count", static_cast<int64>(effects.detachedCount)}}));
    }
}

} // namespace rocks::editor
