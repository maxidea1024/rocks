#include "PlacedPrefabGate.h"

#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral PlacedPrefabNoteText =
    Loc("Inspector.PlacedPrefab.Note",
        "This actor belongs to a prefab instance. It cannot be edited in the level yet.");

} // namespace

InspectorEditState PlacedPrefabGate::EditState(ObjectHandle target, const PropertyPath&) noexcept {
    const WorldDocument* document = source_.Document();
    if (document == nullptr || document->TargetIssue(target) != CommandIssue::PlacedPrefab) {
        return {};
    }

    return {.readOnly = true, .note = Text(PlacedPrefabNoteText)};
}

} // namespace rocks::editor
