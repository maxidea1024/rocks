#include "GraphTextInternal.h"

#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphNameOrder.h>

// 문서·조각 JSON 쓰기다(Docs/Design/NodeGraph 9.4절). 키 순서는 형식이 정한
// 순서이고(JsonWriter는 호출 순서대로 쓴다) 배열은 문서의 정규 순서다. 그래서 같은 입력은 같은
// 바이트다.
namespace rocks::nodegraph {
namespace {

using reflection_text::TextUse;
using namespace text_detail;

// 기본값(+0.0)인지 비트로 본다(-0.0은 기본값과 바이트가 달라 써야 한다).
bool IsPositiveZero(float value) noexcept {
    return platform::BitCast<uint32>(value) == 0;
}

StringView RoleName(GraphRole role) noexcept {
    switch (role) {
    case GraphRole::Main:
        return "Main";
    case GraphRole::Collapsed:
        return "Collapsed";
    case GraphRole::DomainDefined:
        return "DomainDefined";
    }

    return "Main";
}

// 첫 실패를 기억하며 이어 쓰는 도우미다(JsonWriter 오류는 sticky라 마지막 Finish만 봐도 되지만,
// Name· 레코드 값처럼 writer 밖에서 나는 오류를 함께 모은다).
class Writer {
public:
    Writer(GraphTextContext& context, JsonWriter& json, TextUse use, bool records) noexcept
        : context_(context), json_(json), use_(use), records_(records) {
    }

    Result<void> Status() const noexcept {
        return error_ == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error_);
    }

    void Note(const Result<void>& result) noexcept {
        if (!result && error_ == ErrorCode::None) {
            error_ = result.Error();
        }
    }

    void Begin() noexcept {
        Note(json_.BeginObject());
    }

    void End() noexcept {
        Note(json_.EndObject());
    }

    void BeginArray(StringView key) noexcept {
        Note(json_.Key(key));
        Note(json_.BeginArray());
    }

    void EndArray() noexcept {
        Note(json_.EndArray());
    }

    void Key(StringView key) noexcept {
        Note(json_.Key(key));
    }

    void String(StringView key, StringView value) noexcept {
        Note(json_.Key(key));
        Note(json_.String(value));
    }

    void UInt(StringView key, uint64 value) noexcept {
        Note(json_.Key(key));
        Note(json_.UInt64(value));
    }

    void Float(StringView key, float value) noexcept {
        Note(json_.Key(key));
        Note(json_.Float(value));
    }

    void Bool(StringView key, bool value) noexcept {
        Note(json_.Key(key));
        Note(json_.Bool(value));
    }

    void GuidValue(Guid value) noexcept {
        const GuidText text = FormatGuidText(value);
        Note(json_.String(text.View()));
    }

    void GuidKey(StringView key, Guid value) noexcept {
        Note(json_.Key(key));
        GuidValue(value);
    }

    void NameValue(Name name) noexcept {
        auto text = context_.names.Acquire(name);
        if (!text) {
            Note(Result<void>::Failure(text.Error()));
            return;
        }

        Note(json_.String(text.Value().View()));
    }

    void NameKey(StringView key, Name name) noexcept {
        Note(json_.Key(key));
        NameValue(name);
    }

    // 객체 키로 Name 표시 문자열을 쓴다(입력 기본값 객체).
    void NameAsKey(Name name) noexcept {
        auto text = context_.names.Acquire(name);
        if (!text) {
            Note(Result<void>::Failure(text.Error()));
            return;
        }

        Note(json_.Key(text.Value().View()));
    }

    void Record(StringView key, const PropertyRecord& record) noexcept {
        Note(json_.Key(key));
        Note(WriteRecordValue(context_, record, use_, records_, json_));
    }

    void RecordValue(const PropertyRecord& record) noexcept {
        Note(WriteRecordValue(context_, record, use_, records_, json_));
    }

    void Edge(const GraphEdge& edge) noexcept {
        Begin();
        Key("from");
        Note(json_.BeginArray());
        GuidValue(edge.fromNode);
        NameValue(edge.fromPin);
        EndArray();
        Key("to");
        Note(json_.BeginArray());
        GuidValue(edge.toNode);
        NameValue(edge.toPin);
        EndArray();
        if (edge.order != 0) {
            UInt("order", edge.order);
        }

        End();
    }

    void Layout(const NodeLayout& layout) noexcept {
        Key("layout");
        Begin();
        Float("x", layout.position.x);
        Float("y", layout.position.y);
        if (!IsPositiveZero(layout.size.x)) {
            Float("width", layout.size.x);
        }

        if (!IsPositiveZero(layout.size.y)) {
            Float("height", layout.size.y);
        }

        // 접힘이 기본값이다(GD-V142).
        if (!layout.collapsed) {
            Bool("collapsed", false);
        }

        if (layout.bodyLive) {
            Bool("bodyLive", true);
        }

        if (layout.showAdvanced) {
            Bool("showAdvanced", true);
        }

        if (!layout.bubble.IsEmpty()) {
            String("bubble", layout.bubble.View());
        }

        if (layout.bubbleVisible) {
            Bool("bubbleVisible", true);
        }

        End();
    }

    void Node(const GraphNode& node, const NodeLayout* layout) noexcept {
        Begin();
        GuidKey("id", node.id);
        NameKey("type", node.type);
        UInt("typeVersion", node.typeSchemaVersion);
        if (!node.properties.bytes.IsEmpty()) {
            Record("properties", node.properties);
        }

        if (node.enableState == NodeEnableState::Disabled) {
            String("enableState", "Disabled");
        }

        if (!node.inputDefaults.IsEmpty()) {
            Key("inputDefaults");
            Begin();
            for (const PinValueEntry& entry : node.inputDefaults) {
                NameAsKey(entry.pin);
                RecordValue(entry.value);
            }

            End();
        }

        if (!node.retainedPins.IsEmpty()) {
            BeginArray("retainedPins");
            for (const RetainedPin& pin : node.retainedPins) {
                Begin();
                NameKey("key", pin.key);
                String("direction",
                       pin.direction == PinDirection::Input ? StringView("Input") : "Output");
                if (pin.lastType != 0) {
                    UInt("lastType", pin.lastType);
                }

                if (!pin.value.bytes.IsEmpty()) {
                    Record("value", pin.value);
                }

                End();
            }

            EndArray();
        }

        if (layout != nullptr) {
            Layout(*layout);
        }

        End();
    }

    void Comment(const CommentBox& comment) noexcept {
        Begin();
        GuidKey("id", comment.id);
        Float("x", comment.position.x);
        Float("y", comment.position.y);
        Float("width", comment.size.x);
        Float("height", comment.size.y);
        String("text", comment.text.View());
        Key("color");
        Note(json_.BeginArray());
        Note(json_.Float(comment.color.r));
        Note(json_.Float(comment.color.g));
        Note(json_.Float(comment.color.b));
        Note(json_.Float(comment.color.a));
        EndArray();
        UInt("fontSize", comment.fontSize);
        // 기본값이면 쓰지 않는다(옛 문서와 글이 같다 — GD-V88).
        if (!comment.moveContents) {
            Bool("moveContents", false);
        }

        if (comment.showBubble) {
            Bool("showBubble", true);
        }

        if (comment.colorBubble) {
            Bool("colorBubble", true);
        }

        End();
    }

    // 하위 그래프 경계 핀 하나다(10.1절 NG3c): 키·종류·타입 이름·간선 상한을 늘 쓴다.
    void Boundary(const GraphBoundaryPin& pin) noexcept {
        Begin();
        NameKey("key", pin.key);
        String("kind", PinKindName(pin.kind));
        NameKey("type", pin.type);
        UInt("maxEdges", pin.maxEdges);
        End();
    }

    // 그래프의 머리 키(id부터 title까지)다. 문서 그래프(Graph)와 조각 그래프(GraphFragmentGraph)가
    // 같은 키를 쓴다.
    template <class GraphType>
    void GraphHead(const GraphType& graph, StringView title) noexcept {
        GuidKey("id", graph.id);
        String("role", RoleName(graph.role));
        if (graph.domainRole != 0) {
            UInt("domainRole", graph.domainRole);
        }

        if (graph.ownerNode.high != 0 || graph.ownerNode.low != 0) {
            GuidKey("ownerNode", graph.ownerNode);
        }

        BoundaryList("inputs", graph.inputs.View());
        BoundaryList("outputs", graph.outputs.View());
        if (!title.IsEmpty()) {
            String("title", title);
        }
    }

    // 경계 목록이다. 비어 있으면 키를 쓰지 않는다.
    void BoundaryList(StringView key, Span<const GraphBoundaryPin> pins) noexcept {
        if (pins.IsEmpty()) {
            return;
        }

        BeginArray(key);
        for (const GraphBoundaryPin& pin : pins) {
            Boundary(pin);
        }

        EndArray();
    }

    void Edges(StringView key, Span<const GraphEdge> edges) noexcept {
        BeginArray(key);
        for (const GraphEdge& edge : edges) {
            Edge(edge);
        }

        EndArray();
    }

    void FragmentNodes(Span<const GraphFragmentNode> nodes) noexcept {
        BeginArray("nodes");
        for (const GraphFragmentNode& node : nodes) {
            Node(node.node, &node.layout);
        }

        EndArray();
    }

    void Comments(Span<const CommentBox> comments) noexcept {
        BeginArray("comments");
        for (const CommentBox& comment : comments) {
            Comment(comment);
        }

        EndArray();
    }

    void Bookmarks(Span<const rocks::nodegraph::Bookmark> bookmarks) noexcept {
        BeginArray("bookmarks");
        for (const rocks::nodegraph::Bookmark& bookmark : bookmarks) {
            Bookmark(bookmark);
        }

        EndArray();
    }

    static StringView PinKindName(PinKind kind) noexcept {
        switch (kind) {
        case PinKind::Data:
            return "Data";
        case PinKind::Flow:
            return "Flow";
        case PinKind::Structural:
            return "Structural";
        }

        return "Unknown";
    }

    void Bookmark(const rocks::nodegraph::Bookmark& bookmark) noexcept {
        Begin();
        UInt("number", bookmark.number);
        Float("x", bookmark.viewCenter.x);
        Float("y", bookmark.viewCenter.y);
        Float("zoom", bookmark.zoom);
        End();
    }

private:
    GraphTextContext& context_;
    JsonWriter& json_;
    TextUse use_;
    bool records_;
    ErrorCode error_ = ErrorCode::None;
};

const GraphLayout* FindGraphLayout(const GraphDocumentLayout* layout, Guid graph) noexcept {
    if (layout == nullptr) {
        return nullptr;
    }

    for (const GraphLayout& entry : layout->graphs) {
        if (entry.graph == graph) {
            return &entry;
        }
    }

    return nullptr;
}

// 정규 순서(노드 id 순)의 배치 배열에서 노드 배치를 찾는다. 정렬되어 있지 않으면 선형으로 찾는다.
const NodeLayout* FindNodeLayout(const GraphLayout* graph, Guid node) noexcept {
    if (graph == nullptr) {
        return nullptr;
    }

    usize low = 0;
    usize high = graph->nodes.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const int32 compared = CompareGuid(graph->nodes[middle].node, node);
        if (compared == 0) {
            return &graph->nodes[middle];
        }

        if (compared < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    for (const NodeLayout& entry : graph->nodes) {
        if (entry.node == node) {
            return &entry;
        }
    }

    return nullptr;
}

// 텍스트 레코드의 type을 모두 바이트로 바꾼 노드들인지다.
bool AllResolved(Span<const GraphFragmentNode> nodes) noexcept {
    for (const GraphFragmentNode& node : nodes) {
        if (!node.unresolvedType.IsEmpty()) {
            return false;
        }
    }

    return true;
}

} // namespace

StringView GraphTextCodeName(GraphTextCode code) noexcept {
    switch (code) {
    case GraphTextCode::JsonSyntax:
        return "JsonSyntax";
    case GraphTextCode::UnsupportedFormat:
        return "UnsupportedFormat";
    case GraphTextCode::UnknownKey:
        return "UnknownKey";
    case GraphTextCode::MissingKey:
        return "MissingKey";
    case GraphTextCode::InvalidValue:
        return "InvalidValue";
    case GraphTextCode::UnknownRecordType:
        return "UnknownRecordType";
    case GraphTextCode::RecordText:
        return "RecordText";
    }

    return StringView();
}

Result<void> GraphTextDiagnostics::Add(GraphTextCode code, JsonPosition position,
                                       StringView message) noexcept {
    auto added = items.TryEmplaceBack(items.GetAllocator());
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    GraphTextDiagnostic& item = *added.Value();
    item.code = code;
    item.line = position.line;
    item.column = position.column;
    return item.message.TryAssign(message);
}

Result<void> WriteGraphDocumentJson(GraphTextContext& context, const GraphDocument& document,
                                    const GraphDocumentLayout* layout,
                                    const GraphTextWriteOptions& options,
                                    StringBuilderBase& out) noexcept {
    JsonWriter json(out);
    Writer writer(context, json, TextUse::Edit, options.records);
    const GraphDocumentLayout* layouts = options.semanticOnly ? nullptr : layout;
    writer.Begin();
    writer.String("format", DocumentFormat);
    writer.UInt("formatVersion", TextFormatVersion);
    writer.NameKey("domain", document.domain);
    writer.UInt("documentFormatVersion", document.documentFormatVersion);
    writer.GuidKey("mainGraph", document.mainGraph);
    writer.BeginArray("graphs");
    for (const Graph& graph : document.graphs) {
        const GraphLayout* graphLayout = FindGraphLayout(layouts, graph.id);
        writer.Begin();
        writer.GraphHead(graph, graphLayout != nullptr ? graphLayout->title.View() : StringView());
        writer.BeginArray("nodes");
        for (const GraphNode& node : graph.nodes) {
            writer.Node(node, FindNodeLayout(graphLayout, node.id));
        }

        writer.EndArray();
        writer.Edges("edges", graph.edges.View());
        if (layouts != nullptr) {
            writer.Comments(graphLayout != nullptr ? graphLayout->comments.View()
                                                   : Span<const CommentBox>());
            writer.Bookmarks(graphLayout != nullptr ? graphLayout->bookmarks.View()
                                                    : Span<const Bookmark>());
        }

        writer.End();
    }

    writer.EndArray();
    writer.End();
    writer.Note(json.Finish());
    return writer.Status();
}

Result<void> WriteGraphFragmentJson(GraphTextContext& context, const GraphFragment& fragment,
                                    const GraphTextWriteOptions& options,
                                    StringBuilderBase& out) noexcept {
    bool resolved = AllResolved(fragment.nodes.View());
    for (const GraphFragmentGraph& graph : fragment.graphs) {
        resolved = resolved && AllResolved(graph.nodes.View());
    }

    if (!resolved) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    JsonWriter json(out);
    Writer writer(context, json, TextUse::Copy, options.records);
    writer.Begin();
    writer.String("format", FragmentFormat);
    writer.UInt("formatVersion", TextFormatVersion);
    writer.NameKey("domain", fragment.domain);
    if (!(fragment.sourceAsset == Guid{})) {
        writer.GuidKey("sourceAsset", fragment.sourceAsset);
    }

    writer.GuidKey("sourceGraph", fragment.sourceGraph);
    writer.FragmentNodes(fragment.nodes.View());
    writer.Edges("edges", fragment.edges.View());
    writer.Edges("externalEdges", fragment.externalEdges.View());
    writer.Comments(fragment.comments.View());
    if (!fragment.graphs.IsEmpty()) {
        writer.BeginArray("graphs");
        for (const GraphFragmentGraph& graph : fragment.graphs) {
            writer.Begin();
            writer.GraphHead(graph, graph.title.View());
            writer.FragmentNodes(graph.nodes.View());
            writer.Edges("edges", graph.edges.View());
            writer.Comments(graph.comments.View());
            writer.Bookmarks(graph.bookmarks.View());
            writer.End();
        }

        writer.EndArray();
    }

    writer.End();
    writer.Note(json.Finish());
    return writer.Status();
}

} // namespace rocks::nodegraph
