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
constexpr TextLiteral InOuterText =
    Loc("AnimationGraphEditor.DebugTarget.InOuter", "{Name} (in {Outer})",
        {.note = "Name is the animation graph that another window edits. Its preview plays that "
                 "graph inside the graph Outer."});
constexpr TextLiteral InOuterPathText = Loc(
    "AnimationGraphEditor.DebugTarget.InOuterPath", "{Name} (in {Outer}) / {Path}",
    {.note = "The same as InOuter. Path is the names of the graph nodes, such as Upper / Aim."});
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
    written = written ? copy.outer.TryAssign(outer.View()) : Move(written);
    written = written ? copy.path.TryAssign(path.View()) : Move(written);
    copy.isInside = isInside;
    copy.outerBytes = outerBytes;
    return written ? Copied::Success(Move(copy)) : Copied::Failure(written.Error());
}

bool AnimationGraphLiveTarget::IsSame(const AnimationGraphLiveTarget& other) const noexcept {
    // 그 창이 바깥 그래프를 바꿔도 안쪽이 같으면 같은 자리다.
    return kind == other.kind && role == other.role && session == other.session &&
           component == other.component && window.Lock() == other.window.Lock() &&
           isInside == other.isInside &&
           EqualsIgnoringAsciiCase(isInside ? InnerPath() : path.View(),
                                   isInside ? other.InnerPath() : other.path.View());
}

StringView AnimationGraphLiveTarget::InnerPath() const noexcept {
    const StringView text = path.View();
    if (outerBytes >= text.ByteCount()) {
        return {};
    }

    const usize first = outerBytes == 0 ? 0 : outerBytes + AnimationPathSeparator.ByteCount();
    return text.SliceBytes(first, text.ByteCount() - first);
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
    if (!outer.IsEmpty()) {
        const Text named = Text::FromValue(name.View());
        const Text around = Text::FromValue(outer.View());
        if (path.IsEmpty() || !AppendPath(text, path.View())) {
            return InOuterText.Format({{"Name", named}, {"Outer", around}});
        }

        // 앞의 구분자는 문구에 있다.
        const usize first = NameSeparator.ByteCount();
        const Text inner = Text::FromValue(text.View().SliceBytes(first, text.ByteCount() - first));
        return InOuterPathText.Format({{"Name", named}, {"Outer", around}, {"Path", inner}});
    }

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
