#include "GraphLinkLabels.h"

#include <Localization/Loc.h>
#include <UiFramework/Text/PlainLabel.h>

namespace rocks::editor {

namespace {

// 같은 이름 뒤 번호다(UE "{Name} ({Count})").
constexpr TextLiteral GraphLinkNumberedLabel =
    Loc("GraphView.ContextMenu.NumberedLink", "{Label} ({Number})",
        {.note = "A context menu link name followed by its occurrence number."});

} // namespace

Result<void> MakeGraphLinkLabels(Span<const GraphLinkName> links, const Text& pattern,
                                 const Text& nodeOnlyPattern, Array<Text>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(links.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < links.Size(); ++index) {
        const GraphLinkName& link = links[index];
        if (link.node == nullptr || link.pin == nullptr) {
            out.Clear();
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        int64 earlier = 0;
        for (usize before = 0; before < index; ++before) {
            if (links[before].node->IsIdentical(*link.node) &&
                links[before].pin->IsIdentical(*link.pin)) {
                ++earlier;
            }
        }

        const Text node = ui::BlankIfEmpty(*link.node);
        Text label = link.pin->IsEmpty()
                         ? Text::Format(nodeOnlyPattern, {{"NodeTitle", node}})
                         : Text::Format(pattern, {{"NodeTitle", node}, {"PinName", *link.pin}});
        if (earlier > 0) {
            label =
                Text::Format(Text(GraphLinkNumberedLabel), {{"Label", label}, {"Number", earlier}});
        }

        (void)out.TryPushBack(static_cast<Text&&>(label));
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
