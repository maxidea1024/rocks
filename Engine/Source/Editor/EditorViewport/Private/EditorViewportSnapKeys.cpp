#include <EditorViewport/EditorViewportSnapKeys.h>

#include <EditorViewport/EditorViewportCommandIds.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

namespace {

// chord가 명령 id의 지금 단축키인가다.
bool IsChordOf(const ui::CommandList& commands, Guid id, const ui::KeyChord& chord) noexcept {
    const ui::CommandInfo* info = commands.Definitions().Find(id);
    if (info == nullptr) {
        return false;
    }

    const ui::CommandChords chords = commands.Bindings().Chords(*info);
    return chord == chords.primary || chord == chords.secondary;
}

} // namespace

bool EditorViewportSnapKeys::OnKey(const EditorViewportKey& key, const ui::CommandList& commands,
                                   EditorViewportGizmoMode mode, uint64 now) noexcept {
    if (!key.down) {
        for (Held& held : held_) {
            if (!held.isHeld || held.key != key.key) {
                continue;
            }

            held.isHeld = false;
            const bool isTap = held.kind != EditorViewportSnapKind::Vertex &&
                               now - held.since < EditorViewportSnapTapNanoseconds;
            if (held.turnedOn && isTap) {
                (void)snapping_.SaveNow();
            } else if (held.turnedOn || isTap) {
                (void)snapping_.Set(held.kind, false);
            }

            return true;
        }

        return false;
    }

    for (const Held& held : held_) {
        if (held.isHeld && held.key == key.key) {
            // 누르고 있는 키의 되풀이다.
            return true;
        }
    }

    const ui::KeyChord chord{.key = key.key,
                             .shift = key.modifiers.shift,
                             .control = key.modifiers.control,
                             .alt = key.modifiers.alt,
                             .super = key.modifiers.super};
    constexpr Guid SlotCommands[SlotCount] = {EditorViewportCurrentSnapToggleCommand,
                                              EditorViewportSurfaceSnappingCommand,
                                              EditorViewportVertexSnapHoldCommand};
    for (usize index = 0; index < SlotCount; ++index) {
        Held& held = held_[index];
        if (key.repeat || held.isHeld || !IsChordOf(commands, SlotCommands[index], chord)) {
            continue;
        }

        const Slot slot = static_cast<Slot>(index);
        if (slot == Slot::Vertex && !commands.IsMapped(EditorViewportVertexSnappingCommand)) {
            continue;
        }

        const EditorViewportSnapKind kind = slot == Slot::Grid ? EditorViewportGridSnapOf(mode)
                                            : slot == Slot::Surface
                                                ? EditorViewportSnapKind::Surface
                                                : EditorViewportSnapKind::Vertex;
        held = {.isHeld = true,
                .turnedOn = !snapping_.IsOn(kind),
                .key = key.key,
                .kind = kind,
                .since = now};
        if (held.turnedOn) {
            (void)snapping_.Set(kind, true, EditorViewportSnapSave::Keep);
        }

        return true;
    }

    return false;
}

void EditorViewportSnapKeys::Cancel() noexcept {
    for (Held& held : held_) {
        if (held.isHeld && held.turnedOn) {
            (void)snapping_.Set(held.kind, false);
        }

        held.isHeld = false;
    }
}

} // namespace rocks::editor
