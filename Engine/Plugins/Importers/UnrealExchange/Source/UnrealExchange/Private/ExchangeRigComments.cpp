#include "ExchangeRigComments.h"

#include <Core/Move.h>
#include <Core/Text/Json.h>

#include "ExchangeContentGuid.h"
#include "ExchangeJsonRead.h"

namespace rocks::exchange_detail {

namespace exchange_rig_comments {

constexpr StringView SourceRole = "graph:rig-comment";
constexpr StringView FailureRole = "graph:rig-failure";
constexpr StringView EventRole = "graph:rig-event";

// 핀의 목록이 이보다 길면 줄인다. 배열의 값은 수천 개일 수 있다.
constexpr usize MaxPinBytes = 1500;

constexpr float NoteWidth = 360.0f;
constexpr float NoteHeight = 160.0f;
constexpr float NoteGap = 24.0f;

constexpr LinearColor FailureColor(0.8f, 0.25f, 0.05f, 1.0f);
constexpr LinearColor EventColor(0.8f, 0.6f, 0.05f, 1.0f);

Result<void> AppendPlace(const ExchangeRigGraphSource& source, const ExchangeRigPinPlace& place,
                         StringBuilderBase& out) noexcept {
    auto written = out.TryAppendFormat("{}.{}", source.Nodes()[place.node].name,
                                       source.Pins()[place.pin].name);
    return written && !place.path.IsEmpty() ? out.TryAppendFormat(".{}", place.path)
                                            : Move(written);
}

float ReadFloat(JsonValue value, float fallback) noexcept {
    double number = 0.0;
    return value.IsValid() && Number(value, number) ? static_cast<float>(number) : fallback;
}

} // namespace exchange_rig_comments

Result<void> ExchangeRigComments::Add(uint32 node, StringView role, StringView text, Vec2 position,
                                      Vec2 size, LinearColor color) noexcept {
    const ExchangeRigSourceNode& source = source_.Nodes()[node];
    const StringView parts[] = {asset_, role, source_.Graphs()[source.graph].path, source.name};
    nodegraph::GraphLayout* layout = nullptr;
    for (nodegraph::GraphLayout& candidate : layout_.graphs) {
        layout = candidate.graph == places_[source.graph] ? &candidate : layout;
    }

    if (layout == nullptr) {
        return Result<void>::Success();
    }

    nodegraph::CommentBox comment(layout->comments.GetAllocator());
    comment.id = HashGuid<ContentHasher>(parts);
    comment.position = position + offsets_[source.graph];
    comment.size = size;
    comment.color = color;
    auto written = comment.text.TryAssign(text);
    return written ? layout->comments.TryPushBack(Move(comment)) : Move(written);
}

Result<void> ExchangeRigComments::AddSource(uint32 node) noexcept {
    using namespace exchange_rig_comments;

    const ExchangeRigSourceNode& source = source_.Nodes()[node];
    StringView text;
    (void)ReadString(Member(source.json, "text"), text);
    const JsonValue size = Member(source.json, "size");
    const bool hasSize = size.IsArray() && size.Size() == 2;
    const JsonValue color = Member(source.json, "color");
    const bool hasColor = color.IsArray() && color.Size() == 4;
    const LinearColor shown =
        hasColor ? LinearColor(ReadFloat(color.At(0), 1.0f), ReadFloat(color.At(1), 1.0f),
                               ReadFloat(color.At(2), 1.0f), ReadFloat(color.At(3), 1.0f))
                 : LinearColor::White();
    return Add(node, SourceRole, text, source.position,
               Vec2(hasSize ? ReadFloat(size.At(0), NoteWidth) : NoteWidth,
                    hasSize ? ReadFloat(size.At(1), NoteHeight) : NoteHeight),
               shown);
}

Result<void> ExchangeRigComments::AppendPins(const ExchangeRigSourceNode& node,
                                             StringBuilderBase& out) noexcept {
    using namespace exchange_rig_comments;

    const usize first = out.View().ByteCount();
    for (uint32 pin = node.firstPin; pin < node.firstPin + node.pinCount; ++pin) {
        if (out.View().ByteCount() - first > MaxPinBytes) {
            return out.TryAppend("\n...");
        }

        const ExchangeRigSourcePin& source = source_.Pins()[pin];
        const JsonValue value = Member(source.json, "value");
        if (value.IsValid() && !source.isExecute) {
            StringBuilder<> text(allocator_);
            JsonWriter writer(text);
            auto written = writer.Value(value);
            if (!written && written.Error() == ErrorCode::OutOfMemory) {
                return written;
            }

            const StringView shown = text.View();
            written = shown.ByteCount() <= MaxPinBytes
                          ? out.TryAppendFormat("\n{} = {}", source.name, shown)
                          : out.TryAppendFormat("\n{} = ...", source.name);
            if (!written) {
                return written;
            }
        }

        for (const uint32 link : source_.LinksInto(pin)) {
            const ExchangeRigSourceLink& item = source_.Link(link);
            auto written = out.TryAppendFormat("\n{}", source.name);
            written = written && !item.to.path.IsEmpty() ? out.TryAppendFormat(".{}", item.to.path)
                                                         : Move(written);
            written = written ? out.TryAppend(" <- ") : Move(written);
            written = written ? AppendPlace(source_, item.from, out) : Move(written);
            if (!written) {
                return written;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigComments::AddFailure(const ExchangeRigFailures::Item& item) noexcept {
    using namespace exchange_rig_comments;

    const ExchangeRigSourceNode& node = source_.Nodes()[item.node];
    StringBuilder<> text(allocator_);
    auto written =
        text.TryAppendFormat("Not imported: {}\n{}\n{}", node.name, node.type, item.reason);
    written = written ? AppendPins(node, text) : Move(written);
    if (!written) {
        return written;
    }

    // 나간 연결은 다시 이을 곳이다.
    const ExchangeRigSourceGraph& graph = source_.Graphs()[node.graph];
    for (const ExchangeRigSourceLink& link : source_.LinksOf(graph)) {
        if (link.from.node != item.node) {
            continue;
        }

        if (text.View().ByteCount() > MaxPinBytes * 2) {
            written = text.TryAppend("\n...");
            break;
        }

        written = text.TryAppendFormat("\n{} -> ", source_.Pins()[link.from.pin].name);
        written = written ? AppendPlace(source_, link.to, text) : Move(written);
        if (!written) {
            return written;
        }
    }

    return written ? Add(item.node, FailureRole, text.View(), node.position,
                         Vec2(NoteWidth, NoteHeight), FailureColor)
                   : Move(written);
}

Result<void> ExchangeRigComments::AddDisabledEvent(uint32 event, StringView target) noexcept {
    using namespace exchange_rig_comments;

    StringBuilder<> text(allocator_);
    if (auto written = text.TryAppendFormat(
            "This event does nothing: some nodes that it needs were not imported.\nFill in the "
            "nodes that are marked \"Not imported\", then connect Then to Execute of {}.",
            target);
        !written) {
        return written;
    }

    const Vec2 position = source_.Nodes()[event].position;
    return Add(event, EventRole, text.View(), Vec2(position.x, position.y - NoteHeight - NoteGap),
               Vec2(NoteWidth, NoteHeight), EventColor);
}

} // namespace rocks::exchange_detail
