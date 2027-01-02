#include "PlacedPrefabGate.h"

#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral PlacedPrefabNoteText =
    Loc("Inspector.PlacedPrefab.Note",
        "This actor belongs to a prefab instance. It cannot be edited in the level yet.");

constexpr TextLiteral PlacedPrefabTransformNoteText =
    Loc("Inspector.PlacedPrefab.TransformNote",
        "The placement of the prefab instance sets this transform. Move the instance instead.");

constexpr TextLiteral PlacedPrefabIdentityNoteText =
    Loc("Inspector.PlacedPrefab.IdentityNote",
        "The prefab instance has its own name and folder. They cannot be changed on an actor "
        "inside it.");

constexpr TextLiteral PlacedPrefabEventNoteText =
    Loc("Inspector.PlacedPrefab.EventNote",
        "The level cannot save event bindings of a prefab instance yet.");

// 막은 까닭의 안내다. 놓은 prefab의 까닭이 아니면 빈 Text다.
Text NoteOf(CommandIssue issue) noexcept {
    switch (issue) {
    case CommandIssue::PlacedPrefab:
        return Text(PlacedPrefabNoteText);
    case CommandIssue::PlacedPrefabTransform:
        return Text(PlacedPrefabTransformNoteText);
    case CommandIssue::PlacedPrefabIdentity:
        return Text(PlacedPrefabIdentityNoteText);
    case CommandIssue::PlacedPrefabEvent:
        return Text(PlacedPrefabEventNoteText);
    default:
        return Text{};
    }
}

} // namespace

InspectorEditState PlacedPrefabGate::EditState(ObjectHandle target,
                                               const PropertyPath& path) noexcept {
    const WorldDocument* document = source_.Document();
    if (document == nullptr || path.steps.IsEmpty()) {
        return {};
    }

    EditQuery query{path.steps[0].fieldId, path, EditOrigin::User};
    Text note = NoteOf(document->FieldIssue(target, query));
    if (note.IsEmpty()) {
        return {};
    }

    query.kind = EditChangeKind::ResetToDefault;
    return {.readOnly = true,
            .allowsReset = document->FieldIssue(target, query) == CommandIssue::None,
            .note = Move(note)};
}

} // namespace rocks::editor
