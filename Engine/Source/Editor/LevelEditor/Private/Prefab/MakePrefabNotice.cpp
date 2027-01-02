#include "MakePrefabNotice.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../LevelScript/LevelScriptActorName.h"

#include <Core/Error.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <World/World.h>

namespace rocks::editor {

namespace make_prefab_notice_file {

namespace {

constexpr TextLiteral FailedText =
    Loc("LevelEditor.MakePrefab.Failed",
        "The prefab could not be created from the selection. Check the log for details.");
constexpr TextLiteral UsedPathText =
    Loc("LevelEditor.MakePrefab.UsedPath",
        "An asset with this name already exists. Choose another name.");
constexpr TextLiteral EmptyText =
    Loc("LevelEditor.MakePrefab.Empty", "Select the actors to put in the prefab.");
constexpr TextLiteral SeveralLevelsText =
    Loc("LevelEditor.MakePrefab.SeveralLevels",
        "The selected actors are in different levels. Select actors of one level.");
constexpr TextLiteral UnsaveableText =
    Loc("LevelEditor.MakePrefab.Unsaveable", "{Actor} cannot be saved in a prefab.");
constexpr TextLiteral NativeDataText =
    Loc("LevelEditor.MakePrefab.NativeData",
        "The selection has data that a prefab cannot hold, such as terrain heights or painted "
        "foliage.");
constexpr TextLiteral ReadOnlyText =
    Loc("LevelEditor.MakePrefab.ReadOnly",
        "The level of the selected actors, or a level that refers to them, is read-only.");
constexpr TextLiteral OutsideText =
    Loc("LevelEditor.MakePrefab.Outside",
        "The selected actors refer to an object outside the selection. Select that object too, or "
        "clear the reference.");
constexpr TextLiteral FixedText =
    Loc("LevelEditor.MakePrefab.Fixed",
        "{Actor} has an event binding or a reference to the selection that cannot be moved to the "
        "new prefab. Select it too, or remove the reference.");
constexpr TextLiteral ShearText =
    Loc("LevelEditor.MakePrefab.Shear",
        "{Actor} is skewed by the scale of its parent. Detach it first.");
constexpr TextLiteral NestedText =
    Loc("LevelEditor.MakePrefab.Nested",
        "{Actor} is attached to or from a prefab instance or a child actor. Detach it first.");
constexpr TextLiteral InstanceText =
    Loc("LevelEditor.MakePrefab.Instance",
        "A selected prefab instance cannot be nested in the new prefab. Check the log for "
        "details.");
constexpr TextLiteral PartText =
    Loc("LevelEditor.MakePrefab.Part",
        "{Actor} is a part of another actor and cannot be put in a prefab on its own.");
constexpr TextLiteral UnknownActorText =
    Loc("LevelEditor.MakePrefab.UnknownActor", "A selected actor",
        {.note = "Stands in for an actor name at the start of a sentence."});
constexpr TextLiteral AssetKeptText =
    Loc("LevelEditor.MakePrefab.AssetKept",
        "{Reason}\n\nThe level was not changed, but the new prefab asset was kept.");

// object가 든 Actor의 이름이다.
Text ActorText(Allocator& allocator, World& world, ObjectHandle object) noexcept {
    String name(allocator);
    const ObjectHandle actor = object.IsNull() ? object : world.GetOwningActor(object);
    if (actor.IsNull() || !ReadActorName(world, actor, name)) {
        return Text(UnknownActorText);
    }

    return Text::FromValue(name.View());
}

Text ReasonText(Allocator& allocator, World& world, const CommandResult& result,
                const MakePrefabFailure& failure) noexcept {
    const auto named = [&](const TextLiteral& pattern) noexcept {
        return Text::Format(pattern, {{"Actor", ActorText(allocator, world, failure.object)}});
    };
    switch (failure.refusal) {
    case MakePrefabRefusal::Empty:
        return Text(EmptyText);
    case MakePrefabRefusal::SeveralLevels:
        return Text(SeveralLevelsText);
    case MakePrefabRefusal::Unsaveable:
        return named(UnsaveableText);
    case MakePrefabRefusal::NativeData:
        return Text(NativeDataText);
    case MakePrefabRefusal::ReadOnlyLevel:
        return Text(ReadOnlyText);
    case MakePrefabRefusal::OutsideReference:
        return Text(OutsideText);
    case MakePrefabRefusal::FixedReference:
        return named(FixedText);
    case MakePrefabRefusal::Shear:
        return named(ShearText);
    case MakePrefabRefusal::NestedAttachment:
        return named(NestedText);
    case MakePrefabRefusal::Instance:
        return Text(InstanceText);
    case MakePrefabRefusal::PartOfAnother:
        return named(PartText);
    case MakePrefabRefusal::None:
        break;
    }

    return result.error == ErrorCode::AlreadyExists ? Text(UsedPathText) : Text(FailedText);
}

} // namespace

} // namespace make_prefab_notice_file

using namespace make_prefab_notice_file;

Text MakePrefabFailureText(Allocator& allocator, World& world, const CommandResult& result,
                           const MakePrefabFailure& failure) noexcept {
    Text reason = ReasonText(allocator, world, result, failure);
    return failure.asset == AssetId{} ? Move(reason)
                                      : Text::Format(AssetKeptText, {{"Reason", reason}});
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
