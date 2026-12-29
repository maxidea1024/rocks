#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphLiveTarget.h"

#include "../AnimationGraphWindow.h"

#include <AnimationGraph/AnimationPathName.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Localization/Loc.h>

#include <Base/InitializerList.h>

namespace rocks::editor {

namespace animation_graph_live_target {

constexpr TextLiteral PlayerText =
    Loc("AnimationGraphEditor.DebugTarget.Player", "Tryout {Number} / {Name}",
        {.note = "A character of one of several players that run in the editor."});
constexpr StringView NameSeparator = " / ";

// path의 이름들을 구분자와 함께 뒤에 붙인다.
Result<void> AppendPath(String& text, StringView path) noexcept {
    const char separator = AnimationPathSeparator.Data()[0];
    usize first = 0;
    Result<void> added = Result<void>::Success();
    for (usize index = 0; added && index <= path.ByteCount(); ++index) {
        if (index < path.ByteCount() && path.Data()[index] != separator) {
            continue;
        }

        added = text.TryAppend(NameSeparator);
        added = added ? text.TryAppend(path.SliceBytes(first, index - first)) : Move(added);
        first = index + 1;
    }

    return added;
}

} // namespace animation_graph_live_target

Result<AnimationGraphLiveTarget> AnimationGraphLiveTarget::Clone() const noexcept {
    using Copied = Result<AnimationGraphLiveTarget>;
    AnimationGraphLiveTarget copy(name.GetAllocator(), kind);
    copy.role = role;
    copy.session = session;
    copy.component = component;
    copy.player = player;
    copy.window = window;
    Result<void> written = copy.name.TryAssign(name.View());
    written = written ? copy.path.TryAssign(path.View()) : Move(written);
    return written ? Copied::Success(Move(copy)) : Copied::Failure(written.Error());
}

bool AnimationGraphLiveTarget::IsSame(const AnimationGraphLiveTarget& other) const noexcept {
    return kind == other.kind && role == other.role && session == other.session &&
           component == other.component && window.Lock() == other.window.Lock() &&
           EqualsIgnoringAsciiCase(path.View(), other.path.View());
}

bool AnimationGraphLiveTarget::IsNamedLike(const AnimationGraphLiveTarget& other) const noexcept {
    return kind == other.kind && role == other.role && player == other.player &&
           EqualsIgnoringAsciiCase(name.View(), other.name.View()) &&
           EqualsIgnoringAsciiCase(path.View(), other.path.View());
}

Text AnimationGraphLiveTarget::Label(Allocator& allocator) const noexcept {
    using namespace animation_graph_live_target;
    if (kind != AnimationGraphLiveTargetKind::Tryout &&
        kind != AnimationGraphLiveTargetKind::Window) {
        return {};
    }

    String text(allocator);
    Result<void> written = text.TryAssign(name.View());
    if (written && !path.IsEmpty()) {
        written = AppendPath(text, path.View());
    }

    Text shown = Text::FromValue(written ? text.View() : name.View());
    return player != OnePlayer ? Text::Format(PlayerText, {{"Number", Text::Integer(player)},
                                                           {"Name", shown.Clone()}})
                               : Move(shown);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
