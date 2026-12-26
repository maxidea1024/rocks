#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundGraphMemberNameText.h"

#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral EmptyNameText =
    Loc("SoundGraphEditor.Members.EmptyName", "The name cannot be empty");
constexpr TextLiteral LongNameText =
    Loc("SoundGraphEditor.Members.LongName", "The name is too long");
constexpr TextLiteral TakenNameText =
    Loc("SoundGraphEditor.Members.TakenName", "Another member already uses this name");
constexpr TextLiteral ReservedNameText = Loc("SoundGraphEditor.Members.ReservedName",
                                             "This name is reserved for the audio channel pins");

} // namespace

Text SoundGraphMemberNameRejectText(soundgraph::SoundGraphMemberNameReject reject) noexcept {
    using Reject = soundgraph::SoundGraphMemberNameReject;
    switch (reject) {
    case Reject::Empty:
        return Text(EmptyNameText);
    case Reject::TooLong:
        return Text(LongNameText);
    case Reject::Taken:
        return Text(TakenNameText);
    case Reject::Reserved:
        return Text(ReservedNameText);
    case Reject::None:
        break;
    }

    return Text();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
