#include <GraphView/GraphFind.h>

#include <Base/InitializerList.h>
#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/Unicode.h>
#include <GraphView/GraphNodeContent.h>
#include <GraphView/GraphNodeContentBuilder.h>
#include <NodeGraph/GraphSchema.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::editor {

namespace {

// 정렬에 쓰는 글과 찾은 것이다.
struct FindEntry {
    explicit FindEntry(Allocator& allocator) noexcept : sortKey(allocator), item(allocator) {
    }

    String sortKey;
    GraphFindItem item;
};

bool FindEntryBefore(const FindEntry& left, const FindEntry& right) noexcept {
    const int order = StringView::CompareBytes(left.sortKey.View(), right.sortKey.View());
    if (order != 0) {
        return order < 0;
    }

    if (left.item.position.y != right.item.position.y) {
        return left.item.position.y < right.item.position.y;
    }

    return left.item.position.x < right.item.position.x;
}

const nodegraph::GraphLayout* FindLayoutOf(const nodegraph::GraphDocumentLayout& layout,
                                           Guid graph) noexcept {
    for (const nodegraph::GraphLayout& entry : layout.graphs) {
        if (entry.graph == graph) {
            return &entry;
        }
    }

    return nullptr;
}

const nodegraph::NodeLayout* FindNodeLayoutOf(const nodegraph::GraphLayout* layout,
                                              Guid node) noexcept {
    if (layout == nullptr) {
        return nullptr;
    }

    for (const nodegraph::NodeLayout& entry : layout->nodes) {
        if (entry.node == node) {
            return &entry;
        }
    }

    return nullptr;
}

const nodegraph::CommentBox* FindCommentOf(const nodegraph::GraphLayout* layout,
                                           Guid comment) noexcept {
    if (layout == nullptr) {
        return nullptr;
    }

    for (const nodegraph::CommentBox& entry : layout->comments) {
        if (entry.id == comment) {
            return &entry;
        }
    }

    return nullptr;
}

// 결과의 한 줄에 들어가게 줄바꿈과 탭을 빈칸으로 바꾼다.
Result<Text> OneLine(Allocator& allocator, StringView text) noexcept {
    constexpr StringView Breaks = "\r\n\t";
    StringBuilder<> line(allocator);
    usize from = 0;
    for (usize at = 0; at <= text.ByteCount(); ++at) {
        if (at < text.ByteCount() && Breaks.Find(text.SliceBytes(at, 1)) == StringView::NotFound) {
            continue;
        }

        if (at > from) {
            if (from > 0) {
                if (auto spaced = line.TryAppend(" "); !spaced) {
                    return Result<Text>::Failure(spaced.Error());
                }
            }

            if (auto added = line.TryAppend(text.SliceBytes(from, at - from)); !added) {
                return Result<Text>::Failure(added.Error());
            }
        }

        from = at + 1;
    }

    return Result<Text>::Success(Text::FromValue(line.View()));
}

// 핀 값을 보이는 글로 out에 쓴다. 에셋은 이름을 모르므로 비운다(호스트 글이 이름을 준다).
Result<void> AppendPinValue(const GraphNodePinValue& value, const GraphFindTextResolver& resolve,
                            String& out) noexcept {
    using nodegraph::GraphPinValueKind;
    StringBuilder<> text(out.GetAllocator());
    const nodegraph::GraphPinValue& stored = value.value;
    Result<void> written = Result<void>::Success();
    switch (value.info.kind) {
    case GraphPinValueKind::Bool:
        written = text.TryAppend(stored.boolean ? StringView("true") : StringView("false"));
        break;
    case GraphPinValueKind::Integer:
        written = text.TryAppendFormat("{}", stored.integer);
        break;
    case GraphPinValueKind::Float:
    case GraphPinValueKind::Vector2:
    case GraphPinValueKind::Vector3:
    case GraphPinValueKind::Vector4:
    case GraphPinValueKind::Color: {
        const uint32 count = nodegraph::GraphPinValueComponentCount(value.info.kind);
        for (uint32 index = 0; written && index < count; ++index) {
            // 저장은 float라 float로 써야 0.1이 0.1로 보인다.
            const float component = static_cast<float>(stored.components[index]);
            written = index == 0 ? text.TryAppendFormat("{}", component)
                                 : text.TryAppendFormat(", {}", component);
        }

        break;
    }
    case GraphPinValueKind::Enum:
        for (const nodegraph::GraphPinEnumEntry& entry : value.info.enumEntries) {
            if (entry.value == stored.enumValue) {
                written = text.TryAppend(entry.name);
                break;
            }
        }

        break;
    case GraphPinValueKind::Text:
        return resolve.Execute(value.text, out);
    case GraphPinValueKind::None:
    case GraphPinValueKind::Asset:
        break;
    }

    if (!written) {
        return written;
    }

    return out.TryAppend(text.View());
}

class GraphFinder final {
public:
    GraphFinder(Allocator& allocator, const GraphFindInput& input) noexcept
        : allocator_(allocator), input_(input), entries_(allocator), text_(allocator),
          shown_(allocator) {
    }

    // 노드의 그릴 내용을 만든다. 접은 고급 핀도 넣는다.
    Result<void> BuildContent(const nodegraph::Graph& graph, const nodegraph::GraphNode& node,
                              const nodegraph::NodeLayout* layout, GraphNodeContent& out) noexcept {
        nodegraph::NodeLayout open(allocator_);
        open.node = node.id;
        open.showAdvanced = true;
        // 숨긴 말풍선의 글도 찾는다(UE NodeComment).
        open.bubbleVisible = true;
        if (layout != nullptr) {
            if (auto copied = open.bubble.TryAssign(layout->bubble.View()); !copied) {
                return copied;
            }
        }

        Array<nodegraph::GraphEdge> edgesOut(allocator_);
        if (auto collected = input_.view.CollectEdgesFrom(graph, node.id, Name(), edgesOut);
            !collected) {
            return collected;
        }

        return BuildGraphNodeContent(allocator_,
                                     {.view = input_.view,
                                      .graph = graph,
                                      .node = node,
                                      .layout = &open,
                                      .visuals = input_.visuals,
                                      .edgesIn = input_.view.EdgesInto(graph, node.id),
                                      .edgesOut = edgesOut.View(),
                                      .markMessage = {},
                                      .presenter = input_.presenter},
                                     out);
    }

    // terms가 null이면 맞는지 보지 않고 핀 없이 넣는다.
    Result<void> AddNode(const nodegraph::Graph& graph, const nodegraph::GraphNode& node,
                         const nodegraph::NodeLayout* layout,
                         const GraphFindTerms* terms) noexcept {
        GraphNodeContent content(allocator_);
        if (auto built = BuildContent(graph, node, layout, content); !built) {
            return built;
        }

        FindEntry entry(allocator_);
        GraphFindWords words(allocator_);
        if (input_.source != nullptr) {
            if (auto described = input_.source->Describe(input_.view, graph, node, words);
                !described) {
                return described;
            }
        }

        String typeName(allocator_);
        if (auto named = nodegraph::ReadGraphNodeTypeName(input_.view, node, typeName); !named) {
            return named;
        }

        if (terms != nullptr) {
            auto matched = MatchNode(node, content, typeName.View(), words, *terms, entry.item);
            if (!matched || !matched.Value()) {
                return matched ? Result<void>::Success() : Result<void>::Failure(matched.Error());
            }
        }

        if (layout != nullptr && !layout->bubble.IsEmpty()) {
            auto bubble = OneLine(allocator_, layout->bubble.View());
            if (!bubble) {
                return Result<void>::Failure(bubble.Error());
            }

            entry.item.bubble = Move(bubble.Value());
        }

        entry.item.graph = graph.id;
        entry.item.id = node.id;
        shown_.Clear();
        if (auto resolved = input_.resolve.Execute(content.title, shown_); !resolved) {
            return resolved;
        }

        if (!(shown_.View() == typeName.View())) {
            entry.item.typeName = Text::FromValue(typeName.View());
        }

        entry.item.title = Move(content.title);
        entry.item.position = layout != nullptr ? layout->position : Vec2{};
        return AddEntry(Move(entry));
    }

    Result<void> AddComment(Guid graph, const nodegraph::CommentBox& comment,
                            const GraphFindTerms* terms) noexcept {
        if (terms != nullptr) {
            text_.Clear();
            if (auto added = text_.Add(comment.text.View()); !added) {
                return added;
            }

            if (!terms->Matches(text_)) {
                return Result<void>::Success();
            }
        }

        auto title = OneLine(allocator_, comment.text.View());
        if (!title) {
            return Result<void>::Failure(title.Error());
        }

        FindEntry entry(allocator_);
        entry.item.kind = GraphFindItemKind::Comment;
        entry.item.graph = graph;
        entry.item.id = comment.id;
        entry.item.title = Move(title.Value());
        entry.item.position = comment.position;
        return AddEntry(Move(entry));
    }

    // 정렬해 out으로 옮긴다.
    Result<void> Finish(Array<GraphFindItem>& out) noexcept {
        algo::Sort(entries_.View(), &FindEntryBefore);
        if (auto reserved = out.TryReserve(entries_.Size()); !reserved) {
            return reserved;
        }

        for (FindEntry& entry : entries_) {
            entry.item.number = static_cast<uint32>(out.Size() + 1);
            if (auto added = out.TryPushBack(Move(entry.item)); !added) {
                out.Clear();
                return added;
            }
        }

        return Result<void>::Success();
    }

private:
    Result<void> AddText(const Text& text) noexcept {
        shown_.Clear();
        if (auto resolved = input_.resolve.Execute(text, shown_); !resolved) {
            return resolved;
        }

        return text_.Add(shown_.View());
    }

    Result<bool> MatchNode(const nodegraph::GraphNode& node, const GraphNodeContent& content,
                           StringView typeName, const GraphFindWords& words,
                           const GraphFindTerms& terms, GraphFindItem& item) noexcept {
        text_.Clear();
        auto written = AddText(content.title);
        if (written) {
            written = AddText(content.titleDetails);
        }

        if (written) {
            written = text_.Add(typeName);
        }

        if (written) {
            written = AddText(content.typeText);
        }

        if (written) {
            written = AddText(content.bubble);
        }

        if (written) {
            written = text_.Append(words.text);
        }

        if (!written) {
            return Result<bool>::Failure(written.Error());
        }

        bool found = terms.Matches(text_);
        for (const Array<GraphNodePinContent>* pins : {&content.inputs, &content.outputs}) {
            for (const GraphNodePinContent& pin : *pins) {
                auto matched = MatchPin(pin, terms, item.pins);
                if (!matched) {
                    return matched;
                }

                found = found || matched.Value();
            }
        }

        if (!found && input_.source != nullptr) {
            found = input_.source->MatchesInside(node, terms);
            item.inside = found;
        }

        return Result<bool>::Success(found);
    }

    Result<bool> MatchPin(const GraphNodePinContent& pin, const GraphFindTerms& terms,
                          Array<GraphFindPin>& out) noexcept {
        auto lease = input_.view.Registry().Names().Acquire(pin.key);
        if (!lease) {
            return Result<bool>::Failure(lease.Error());
        }

        const StringView key = lease.Value().View();
        text_.Clear();
        auto written = AddText(pin.name);
        if (written) {
            written = text_.Add(key);
        }

        String value(allocator_);
        if (written) {
            written = AppendPinValue(pin.value, input_.resolve, value);
        }

        if (written) {
            written = text_.Add(value.View());
        }

        if (written) {
            written = AddTypeName(pin.type);
        }

        if (!written) {
            return Result<bool>::Failure(written.Error());
        }

        if (!terms.Matches(text_)) {
            return Result<bool>::Success(false);
        }

        GraphFindPin found;
        found.key = pin.key;
        found.direction = pin.direction;
        found.kind = pin.kind;
        found.color = pin.color;
        found.name = pin.name.IsEmpty() ? Text::FromValue(key) : pin.name.Clone();
        found.value = Text::FromValue(value.View());
        found.number = static_cast<uint32>(out.Size() + 1);
        if (auto added = out.TryPushBack(Move(found)); !added) {
            return Result<bool>::Failure(added.Error());
        }

        return Result<bool>::Success(true);
    }

    Result<void> AddTypeName(nodegraph::PinTypeId type) noexcept {
        const nodegraph::GraphSchema* schema =
            input_.view.Registry().FindSchema(input_.view.Document().domain);
        if (schema == nullptr || type >= schema->PinTypes().Count()) {
            return Result<void>::Success();
        }

        return text_.Add(schema->PinTypes().types[type].name);
    }

    Result<void> AddEntry(FindEntry&& entry) noexcept {
        StringBuilder<> folded(allocator_);
        for (const Text* part : {&entry.item.title, &entry.item.typeName}) {
            shown_.Clear();
            if (auto resolved = input_.resolve.Execute(*part, shown_); !resolved) {
                return resolved;
            }

            if (auto fold = TrySimpleCaseFold(shown_.View(), folded); !fold) {
                return fold;
            }

            // 제목의 끝을 나눠야 "A"가 "Ab"보다 앞선다.
            if (!shown_.IsEmpty()) {
                if (auto ended = folded.TryAppend("\n"); !ended) {
                    return ended;
                }
            }
        }

        if (auto copied = entry.sortKey.TryAssign(folded.View()); !copied) {
            return copied;
        }

        return entries_.TryPushBack(Move(entry));
    }

    Allocator& allocator_;
    const GraphFindInput& input_;
    Array<FindEntry> entries_;
    GraphFindText text_;
    String shown_;
};

bool HasPin(const GraphNodeContent& content, const GraphFindPin& pin) noexcept {
    const Array<GraphNodePinContent>& pins =
        pin.direction == nodegraph::PinDirection::Input ? content.inputs : content.outputs;
    for (const GraphNodePinContent& entry : pins) {
        if (entry.key == pin.key) {
            return true;
        }
    }

    return false;
}

} // namespace

Result<void> FindInGraphs(Allocator& allocator, const GraphFindInput& input,
                          const GraphFindTerms& terms, Array<GraphFindItem>& out) noexcept {
    out.Clear();
    if (terms.IsEmpty()) {
        return Result<void>::Success();
    }

    if (input.source != nullptr) {
        input.source->BeginSearch();
    }

    GraphFinder finder(allocator, input);
    for (const nodegraph::Graph& graph : input.view.Document().graphs) {
        const nodegraph::GraphLayout* layout = FindLayoutOf(input.layout, graph.id);
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (auto added = finder.AddNode(graph, node, FindNodeLayoutOf(layout, node.id), &terms);
                !added) {
                return added;
            }
        }

        if (layout == nullptr) {
            continue;
        }

        for (const nodegraph::CommentBox& comment : layout->comments) {
            if (auto added = finder.AddComment(graph.id, comment, &terms); !added) {
                return added;
            }
        }
    }

    return finder.Finish(out);
}

Result<void> DescribeGraphNodes(Allocator& allocator, const GraphFindInput& input,
                                Span<const Guid> nodes, Array<GraphFindItem>& out) noexcept {
    out.Clear();
    GraphFinder finder(allocator, input);
    for (const nodegraph::Graph& graph : input.view.Document().graphs) {
        const nodegraph::GraphLayout* layout = FindLayoutOf(input.layout, graph.id);
        for (const Guid& id : nodes) {
            const nodegraph::GraphNode* node = input.view.FindNode(graph, id);
            if (node == nullptr) {
                continue;
            }

            if (auto added = finder.AddNode(graph, *node, FindNodeLayoutOf(layout, id), nullptr);
                !added) {
                return added;
            }
        }
    }

    return finder.Finish(out);
}

Result<bool> PruneGraphFindItems(Allocator& allocator, const GraphFindInput& input, bool pins,
                                 Array<GraphFindItem>& items) noexcept {
    GraphFinder finder(allocator, input);
    bool removed = false;
    for (usize index = items.Size(); index > 0; --index) {
        GraphFindItem& item = items[index - 1];
        const nodegraph::Graph* graph = input.view.FindGraph(item.graph);
        const nodegraph::GraphLayout* layout = FindLayoutOf(input.layout, item.graph);
        if (item.kind == GraphFindItemKind::Comment) {
            if (FindCommentOf(layout, item.id) == nullptr) {
                (void)items.TryRemoveAt(index - 1);
                removed = true;
            }

            continue;
        }

        const nodegraph::GraphNode* node =
            graph != nullptr ? input.view.FindNode(*graph, item.id) : nullptr;
        if (node == nullptr) {
            (void)items.TryRemoveAt(index - 1);
            removed = true;
            continue;
        }

        if (!pins || item.pins.IsEmpty()) {
            continue;
        }

        GraphNodeContent content(allocator);
        if (auto built =
                finder.BuildContent(*graph, *node, FindNodeLayoutOf(layout, item.id), content);
            !built) {
            return Result<bool>::Failure(built.Error());
        }

        for (usize pin = item.pins.Size(); pin > 0; --pin) {
            if (!HasPin(content, item.pins[pin - 1])) {
                (void)item.pins.TryRemoveAt(pin - 1);
                removed = true;
            }
        }
    }

    return Result<bool>::Success(removed);
}

} // namespace rocks::editor
