#include "ActorAttachReason.h"

#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral SelfText = Loc("Outliner.Drop.Self", "Cannot attach to itself");
constexpr TextLiteral ChildText = Loc("Outliner.Drop.Child", "Cannot attach to a child");
constexpr TextLiteral NoRootText = Loc("Outliner.Drop.NoRoot", "The actor has no root component");
constexpr TextLiteral AttachedText = Loc("Outliner.Drop.Attached", "Already attached");
constexpr TextLiteral MobilityText =
    Loc("Outliner.Drop.Mobility",
        "Cannot attach an actor with Static mobility to an actor that is not Static");
constexpr TextLiteral PlacedPrefabText =
    Loc("Outliner.Drop.PlacedPrefab",
        "Actors of a prefab instance cannot be moved or attached in the level yet");

} // namespace

Optional<Text> ActorAttachReason(ActorAttachCheck check) noexcept {
    switch (check) {
    case ActorAttachCheck::Self:
        return Text(SelfText);
    case ActorAttachCheck::Descendant:
        return Text(ChildText);
    case ActorAttachCheck::NoRootComponent:
        return Text(NoRootText);
    case ActorAttachCheck::AlreadyAttached:
        return Text(AttachedText);
    case ActorAttachCheck::MobilityMismatch:
        return Text(MobilityText);
    case ActorAttachCheck::PlacedPrefab:
        return Text(PlacedPrefabText);
    default:
        return {};
    }
}

} // namespace rocks::editor
