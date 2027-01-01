#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphPinValue.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/GraphSchema.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include <TextureGraphTools/TextureGraphEvaluator.h>
#include <TextureGraphTools/TextureGraphNodeRegistry.h>
#include <TextureGraphTools/TextureNodeType.h>

// 텍스처 그래프 도구 시험의 환경이다(Docs/Design/TextureGraph.ko.md 9장): 등록한 노드 종류와 문서를
// 만드는 도우미.
namespace texture_graph_tools_test_env {

using namespace rocks;
using namespace rocks::texturegraph;

inline constexpr Guid TextureMainGraphId{0x5458475241504831ull, 1};
// 노드 id의 상위 값이다(하위는 1부터 차례).
inline constexpr uint64 TextureNodeIdHigh = 0x54584E4F44455331ull;

struct TextureToolsEnv {
    TextureToolsEnv() noexcept
        : names(allocator), namesReady(names.Initialize().IsOk()), nodes(allocator, names) {
        ready = namesReady && nodes.Initialize().IsOk();
    }

    Name Intern(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name();
    }

    SystemAllocator allocator;
    NamePool names;
    bool namesReady = false;
    TextureGraphNodeRegistry nodes;
    bool ready = false;
};

// 주 그래프 하나인 문서다. 값은 편집기와 같은 길(schema의 EncodePinValue)로 넣는다.
struct TextureDocument {
    explicit TextureDocument(TextureToolsEnv& environment) noexcept
        : env(environment), document(environment.allocator) {
        document.domain = env.Intern(TextureGraphDomainName);
        document.mainGraph = TextureMainGraphId;
        nodegraph::Graph graph(env.allocator);
        graph.id = TextureMainGraphId;
        ready = document.graphs.TryPushBack(Move(graph)).IsOk();
    }

    nodegraph::Graph& Main() noexcept {
        return document.graphs[0];
    }

    // Add와 Connect가 넣는 그래프다.
    nodegraph::Graph& Target() noexcept {
        return document.graphs[target];
    }

    Guid Add(StringView type) noexcept {
        nodegraph::GraphNode node(env.allocator);
        node.id = Guid{TextureNodeIdHigh, ++nodeCount};
        node.type = env.Intern(type);
        node.typeSchemaVersion = TextureNodeVersion;
        const Guid id = node.id;
        ready = Target().nodes.TryPushBack(Move(node)).IsOk() && ready;
        return id;
    }

    nodegraph::GraphNode& Node(Guid id) noexcept {
        for (nodegraph::GraphNode& node : Target().nodes) {
            if (node.id == id) {
                return node;
            }
        }

        platform::Fatal("Texture graph test node is missing");
    }

    void Connect(Guid from, StringView fromPin, Guid to, StringView toPin) noexcept {
        nodegraph::GraphEdge edge;
        edge.fromNode = from;
        edge.fromPin = env.Intern(fromPin);
        edge.toNode = to;
        edge.toPin = env.Intern(toPin);
        ready = Target().edges.TryPushBack(edge).IsOk() && ready;
    }

    // value.kind는 핀에서 정한다. schema가 거부하면 거짓이다.
    bool Set(Guid id, StringView pin, nodegraph::GraphPinValue value) noexcept {
        nodegraph::GraphNode& node = Node(id);
        const Name key = env.Intern(pin);
        const TextureNodePin* description = env.nodes.Catalog().FindInput(node.type, key);
        if (description == nullptr) {
            return false;
        }

        const nodegraph::GraphSchema* schema =
            env.nodes.Registry().FindSchema(env.nodes.Catalog().Domain());
        const nodegraph::GraphReadView view(document, env.nodes.Registry());
        nodegraph::GraphPinValueQuery query;
        query.view = &view;
        query.graph = TextureMainGraphId;
        query.node = &node;
        query.pin = key;
        query.type = static_cast<nodegraph::PinTypeId>(description->type);
        query.allocator = &env.allocator;
        nodegraph::GraphPinValueInfo info;
        if (schema == nullptr || !schema->DescribePinValue(query, info)) {
            return false;
        }

        value.kind = info.kind;
        nodegraph::PinValueEntry entry(env.allocator);
        entry.pin = key;
        if (!schema->EncodePinValue(query, value, entry.value.bytes, reject)) {
            return false;
        }

        return node.inputDefaults.TryPushBack(Move(entry)).IsOk();
    }

    bool SetFloat(Guid id, StringView pin, float value) noexcept {
        return SetColor(id, pin, LinearColor(value, 0.0f, 0.0f, 0.0f));
    }

    bool SetColor(Guid id, StringView pin, LinearColor color) noexcept {
        nodegraph::GraphPinValue value;
        value.components[0] = static_cast<double>(color.r);
        value.components[1] = static_cast<double>(color.g);
        value.components[2] = static_cast<double>(color.b);
        value.components[3] = static_cast<double>(color.a);
        return Set(id, pin, value);
    }

    bool SetInteger(Guid id, StringView pin, int64 number) noexcept {
        nodegraph::GraphPinValue value;
        value.integer = number;
        value.enumValue = number;
        return Set(id, pin, value);
    }

    bool SetText(Guid id, StringView pin, StringView text) noexcept {
        nodegraph::GraphPinValue value;
        value.text = text;
        return Set(id, pin, value);
    }

    // color만 내는 Color 노드다.
    Guid AddColor(LinearColor color) noexcept {
        const Guid id = Add("Texture.Color");
        ready = SetColor(id, "Value", color) && ready;
        return id;
    }

    TextureToolsEnv& env;
    nodegraph::GraphDocument document;
    nodegraph::GraphPinValueReject reject;
    uint64 nodeCount = 0;
    // Target의 번호다. 하위 그래프를 채울 때 바꾼다.
    usize target = 0;
    bool ready = false;
};

// 문서의 노드 하나를 계산한 결과다.
struct TextureEvaluation {
    TextureEvaluation(TextureDocument& document, Guid node, uint32 width, uint32 height,
                      usize output = 0, TextureImageLoader* loader = nullptr,
                      WorkerScheduler* scheduler = nullptr) noexcept
        : image(document.env.allocator) {
        TextureGraphEvaluator evaluator(document.env.allocator, document.env.nodes);
        evaluator.SetLoader(loader);
        evaluator.SetScheduler(scheduler);
        result = evaluator.Open(document.document, problem);
        if (result) {
            result = evaluator.Evaluate(node, output, width, height, image, problem);
        }
    }

    bool IsOk() const noexcept {
        return result.IsOk();
    }

    LinearColor At(uint32 x, uint32 y) const noexcept {
        return image.IsConstant() ? image.At(0, 0) : image.At(x, y);
    }

    TextureImage image;
    TextureGraphProblem problem;
    Result<void> result = Result<void>::Success();
};

inline bool IsNear(const LinearColor& left, const LinearColor& right,
                   float tolerance = 1.0e-5f) noexcept {
    return left.Equals(right, tolerance);
}

} // namespace texture_graph_tools_test_env
