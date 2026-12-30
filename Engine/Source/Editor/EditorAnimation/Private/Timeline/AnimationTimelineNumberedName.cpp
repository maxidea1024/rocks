#include "AnimationTimelineNumberedName.h"

#include <Core/Move.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace animation_timeline_numbered_name {

constexpr TextLiteral NumberedText = Invariant("{Number}. {Name}");

} // namespace animation_timeline_numbered_name

Text AnimationTimelineNumberedName(Text&& name, const Optional<uint32>& number) noexcept {
    return number ? animation_timeline_numbered_name::NumberedText.Format(
                        {{"Number", *number}, {"Name", name}})
                  : Move(name);
}

} // namespace rocks::editor
