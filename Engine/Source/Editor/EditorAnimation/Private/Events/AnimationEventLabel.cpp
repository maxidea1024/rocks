#include "AnimationEventLabel.h"

#include "AnimationEventEditing.h"

#include <Animation/AnimationClip.h>
#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace animation_event_label {

constexpr TextLiteral NoneText =
    Loc("AnimationEvents.Event.None", "None",
        {.note = "Shown for an animation event that has neither a name nor a type."});

} // namespace animation_event_label

Text AnimationEventLabel(const AnimationEventEditing& editing, uint32 event) noexcept {
    const Span<const ClipEvent> events = editing.Draft().Events();
    Text label;
    if (event < events.Size()) {
        const ClipEvent& value = events[event];
        label = editing.NameText(!value.name.IsNone() ? value.name : value.type);
    }

    return AnimationEventLabel(Move(label));
}

Text AnimationEventLabel(Text&& name) noexcept {
    return name.IsEmpty() ? Text(animation_event_label::NoneText) : Move(name);
}

} // namespace rocks::editor
