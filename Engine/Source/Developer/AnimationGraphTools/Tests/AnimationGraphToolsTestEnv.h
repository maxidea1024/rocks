#pragma once

#include <Animation/Tests/BlendTestSupport.h>

#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraph/AnimationGraphModule.h>
#include <AnimationGraph/AnimationGraphProgram.h>
#include <AnimationGraph/AnimationGraphValue.generated.h>
#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationValueEvaluator.h>
#include <AnimationGraph/Nodes/AnimationBlendNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationBlendNodeProperties.h>
#include <AnimationGraph/Nodes/AnimationClipNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationClipNodeProperties.h>
#include <AnimationGraph/Nodes/AnimationCurveProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationCurveProperties.h>
#include <AnimationGraph/Nodes/AnimationParameterProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationParameterProperties.h>
#include <AnimationGraph/Nodes/AnimationSavedPoseProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSavedPoseProperties.h>
#include <AnimationGraph/Nodes/AnimationSlotNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSlotNodeProperties.h>
#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphCompiler.h>
#include <AnimationGraphTools/AnimationGraphDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <NodeGraph/GraphValidation.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <ObjectSerialization/StructRecord.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>

// AnimationGraphTools 시험이 함께 쓰는 환경이다(Docs/Design/AnimationGraph 13.13절): 에셋 타입과
// 엔진 노드를 등록한 등록표, 문서를 만드는 도우미.
namespace animation_graph_tools_test {

using namespace rocks;

inline constexpr Guid MainGraphId{0x414e494d47524150ull, 1};
inline constexpr Guid InnerGraphId{0x414e494d47524150ull, 2};
inline constexpr Guid GraphAssetId{0x414e494d47524150ull, 7};
// 노드 id의 상위 값이다. 하위는 1부터 차례다.
inline constexpr uint64 NodeIdHigh = 0x414e494d4e4f4445ull;

using Code = AnimationGraphDiagnosticCode;

struct ToolsEnv {
    ToolsEnv() noexcept
        : nodes(assets.allocator), documentNodes(assets.allocator, assets.names, nodes) {
        ready = assets.Ready() && RegisterAnimationTypes(assets.modules).IsOk() &&
                RegisterAnimationGraphTypes(assets.modules).IsOk() &&
                RegisterBuiltInAnimationNodes(nodes).IsOk() && documentNodes.Update().IsOk();
    }

    Allocator& Memory() noexcept {
        return assets.allocator;
    }

    Name N(StringView text) noexcept {
        auto name = assets.names.TryIntern(text);
        return name ? name.Value() : Name();
    }

    // 속성이나 핀 값의 Record다.
    template <class T>
    Array<uint8> Save(const T& value) noexcept {
        auto lease = assets.types.AcquireValueType(GeneratedType<T>::Id(), TypeKind::Struct);
        if (!lease) {
            platform::Fatal("Animation graph test struct is not registered");
        }

        ObjectRegistry& registry = *assets.source;
        auto saved = SaveStructRecord(assets.allocator, registry, registry.OwnerAccess(),
                                      lease.Value(), &value);
        if (!saved) {
            platform::Fatal("Animation graph test record was not saved");
        }

        return Move(saved.Value());
    }

    Array<uint8> FloatValue(float x, float y = 0.0f, float z = 0.0f) noexcept {
        AnimationGraphValue value;
        value.x = x;
        value.y = y;
        value.z = z;
        return Save(value);
    }

    Array<uint8> ParameterName(StringView name) noexcept {
        AnimationParameterProperties properties;
        properties.name = N(name);
        return Save(properties);
    }

    Array<uint8> SavedPoseName(StringView name) noexcept {
        AnimationSavedPoseProperties properties;
        properties.name = N(name);
        return Save(properties);
    }

    Array<uint8> SlotName(StringView name) noexcept {
        AnimationSlotNodeProperties properties;
        properties.slot = N(name);
        return Save(properties);
    }

    Array<uint8> ClipAsset(Guid clip) noexcept {
        AnimationClipNodeProperties properties;
        properties.clip = {clip};
        return Save(properties);
    }

    Array<uint8> BlendAsset(Guid blend) noexcept {
        AnimationBlendNodeProperties properties;
        properties.blend = {blend};
        return Save(properties);
    }

    Array<uint8> CurveAsset(Guid curve) noexcept {
        AnimationCurveProperties properties;
        properties.curve = {curve};
        return Save(properties);
    }

    asset_test::AssetEnv assets;
    AnimationNodeRegistry nodes;
    AnimationDocumentNodeRegistry documentNodes;
    bool ready = false;
};

// 주 그래프 하나인 문서다. 출력 노드는 넣지 않는다.
struct GraphScene {
    explicit GraphScene(ToolsEnv& environment) noexcept
        : env(environment), document(environment.Memory()), parameters(environment.Memory()),
          assets(environment.Memory()), diagnostics(environment.Memory()),
          program(environment.Memory()) {
        document.domain = env.N(AnimationGraphDomainName);
        document.mainGraph = MainGraphId;
        nodegraph::Graph main(env.Memory());
        main.id = MainGraphId;
        CHECK(document.graphs.TryPushBack(Move(main)));
    }

    nodegraph::Graph& Find(Guid id) noexcept {
        for (nodegraph::Graph& graph : document.graphs) {
            if (graph.id == id) {
                return graph;
            }
        }

        platform::Fatal("Animation graph test graph is missing");
    }

    nodegraph::Graph& Main() noexcept {
        return Find(MainGraphId);
    }

    // 다음에 더하는 노드의 id다. 바꾸면 노드의 순서를 섞을 수 있다.
    void SetNextId(uint64 low) noexcept {
        nextId = low;
    }

    Guid AddTo(Guid graph, StringView type, const Array<uint8>& properties) noexcept {
        const Guid id{NodeIdHigh, nextId++};
        nodegraph::GraphNode node(env.Memory());
        node.id = id;
        node.type = env.N(type);
        const AnimationNodeType* found = env.documentNodes.Catalog().Find(node.type);
        node.typeSchemaVersion = found != nullptr ? found->version : 1;
        CHECK(node.properties.bytes.TryAppend(properties.View()));
        CHECK(Find(graph).nodes.TryPushBack(Move(node)));
        return id;
    }

    // 속성이 있는 노드는 모두 기본값인 Record를 갖는다. 편집기가 만드는 새 노드와 같다.
    Array<uint8> DefaultsOf(StringView type) noexcept {
        const AnimationNodeType* found = env.documentNodes.Catalog().Find(env.N(type));
        if (found == nullptr || found->properties == nullptr) {
            return Array<uint8>(env.Memory());
        }

        nodegraph::NodePropertyWriter writer(env.Memory(), found->properties());
        auto properties = writer.Finish();
        if (!properties) {
            platform::Fatal("Animation graph test properties were not written");
        }

        return Move(properties.Value());
    }

    Guid Add(StringView type) noexcept {
        return AddTo(MainGraphId, type, DefaultsOf(type));
    }

    Guid Add(StringView type, const Array<uint8>& properties) noexcept {
        return AddTo(MainGraphId, type, properties);
    }

    nodegraph::GraphNode& Node(Guid id) noexcept {
        for (nodegraph::Graph& graph : document.graphs) {
            for (nodegraph::GraphNode& node : graph.nodes) {
                if (node.id == id) {
                    return node;
                }
            }
        }

        platform::Fatal("Animation graph test node is missing");
    }

    void ConnectIn(Guid graph, Guid from, StringView fromPin, Guid to, StringView toPin) noexcept {
        nodegraph::GraphEdge edge;
        edge.fromNode = from;
        edge.fromPin = env.N(fromPin);
        edge.toNode = to;
        edge.toPin = env.N(toPin);
        CHECK(Find(graph).edges.TryPushBack(edge));
    }

    void Connect(Guid from, StringView fromPin, Guid to, StringView toPin) noexcept {
        ConnectIn(MainGraphId, from, fromPin, to, toPin);
    }

    // 주 그래프의 owner에 접힌 그래프를 만든다. 경계 핀은 Float 입력과 출력 하나씩이다. 넣은 두
    // 경계 노드의 id를 돌려준다.
    struct Collapsed {
        Guid entry;
        Guid exit;
    };

    Collapsed AddCollapsed(Guid owner, Guid id, StringView input, StringView output) noexcept {
        nodegraph::Graph graph(env.Memory());
        graph.id = id;
        graph.role = nodegraph::GraphRole::Collapsed;
        graph.ownerNode = owner;
        nodegraph::GraphBoundaryPin pin;
        pin.type = env.N("Float");
        pin.key = env.N(input);
        CHECK(graph.inputs.TryPushBack(pin));
        pin.key = env.N(output);
        CHECK(graph.outputs.TryPushBack(pin));
        CHECK(document.graphs.TryPushBack(Move(graph)));
        const Array<uint8> none(env.Memory());
        const Guid entry = AddTo(id, nodegraph::GraphInputNodeTypeName, none);
        return {entry, AddTo(id, nodegraph::GraphOutputNodeTypeName, none)};
    }

    void SetPin(Guid node, StringView pin, const Array<uint8>& record) noexcept {
        nodegraph::PinValueEntry entry(env.Memory());
        entry.pin = env.N(pin);
        CHECK(entry.value.bytes.TryAppend(record.View()));
        CHECK(Node(node).inputDefaults.TryPushBack(Move(entry)));
    }

    void AddParameter(StringView name, AnimationValueType type, float value = 0.0f) noexcept {
        AnimationGraphParameter parameter;
        parameter.name = env.N(name);
        parameter.type = type;
        parameter.defaultValue.x = value;
        CHECK(parameters.TryPushBack(Move(parameter)));
    }

    void AddAsset(AnimationReferenceKind kind, Guid id,
                  AnimationPoseSpace space = AnimationPoseSpace::Pose, uint32 axisCount = 0,
                  bool sameSkeleton = true) noexcept {
        CHECK(assets.TryPushBack(
            AnimationGraphAssetInfo{{kind, id}, space, axisCount, sameSkeleton}));
    }

    // 기준 자세를 출력에 잇는다.
    void AddReferenceOutput() noexcept {
        Connect(Add(AnimationReferencePoseNodeKey), "Pose", Add(AnimationOutputNodeKey), "Result");
    }

    // value를 두 기준 자세 섞기의 무게로 읽는 출력을 만든다.
    void AddWeightOutput(Guid value, StringView pin) noexcept {
        const Guid blend = Add(AnimationTwoWayBlendNodeKey);
        Connect(Add(AnimationReferencePoseNodeKey), "Pose", blend, "A");
        Connect(Add(AnimationReferencePoseNodeKey), "Pose", blend, "B");
        Connect(value, pin, blend, "Weight");
        Connect(blend, "Pose", Add(AnimationOutputNodeKey), "Result");
    }

    Result<void> Compile(AnimationGraphSourceMap* sourceMap = nullptr) noexcept {
        diagnostics.items.Clear();
        CHECK(nodegraph::CanonicalizeGraphDocument(document, nullptr, env.assets.names,
                                                   env.Memory()));
        const AnimationGraphCompileInput input{document,
                                               parameters.View(),
                                               assets.View(),
                                               env.documentNodes.Registry(),
                                               env.documentNodes.Catalog(),
                                               GraphAssetId};
        return CompileAnimationGraph(input, env.Memory(), diagnostics, program, sourceMap);
    }

    // 컴파일이 실패하고 진단이 code 하나뿐인지다. 위치는 graph와 node다.
    bool FailsOnlyWith(Code code, Guid node = Guid{}, Guid graph = MainGraphId) noexcept {
        const auto compiled = Compile();
        return !compiled && compiled.Error() == ErrorCode::InvalidArgument && program.IsEmpty() &&
               HasOnly(code, node, graph, nodegraph::GraphDiagnosticSeverity::Error);
    }

    // 진단이 표시되는 자리다.
    struct Spot {
        Guid node;
        Guid graph = MainGraphId;
    };

    // 컴파일이 실패하고 code가 spots마다 하나씩 있으며 다른 진단은 없는지다. 순서는 보지 않는다.
    template <usize Count>
    bool FailsOnlyAt(Code code, const Spot (&spots)[Count]) noexcept {
        const auto compiled = Compile();
        return !compiled && compiled.Error() == ErrorCode::InvalidArgument && program.IsEmpty() &&
               HasOnlyAt(code, spots, nodegraph::GraphDiagnosticSeverity::Error);
    }

    template <usize Count>
    bool HasOnlyAt(Code code, const Spot (&spots)[Count],
                   nodegraph::GraphDiagnosticSeverity severity) const noexcept {
        if (diagnostics.items.Size() != Count) {
            return false;
        }

        for (const Spot& spot : spots) {
            usize found = 0;
            for (const nodegraph::GraphDiagnostic& item : diagnostics.items) {
                const bool matches = item.code == static_cast<uint32>(code) &&
                                     item.severity == severity && item.asset == GraphAssetId &&
                                     item.graph == spot.graph && item.node == spot.node &&
                                     !item.message.IsEmpty();
                found += matches ? 1 : 0;
            }

            if (found != 1) {
                return false;
            }
        }

        return true;
    }

    bool HasOnly(Code code, Guid node, Guid graph,
                 nodegraph::GraphDiagnosticSeverity severity) const noexcept {
        if (diagnostics.items.Size() != 1) {
            return false;
        }

        const nodegraph::GraphDiagnostic& item = diagnostics.items[0];
        return item.code == static_cast<uint32>(code) && item.severity == severity &&
               item.asset == GraphAssetId && item.graph == graph && item.node == node &&
               !item.message.IsEmpty();
    }

    // 컴파일한 프로그램을 재생 자료로 읽는다.
    SharedPtr<const AnimationGraphData> Load() noexcept {
        auto loaded =
            LoadAnimationProgram(program.View(), env.nodes, env.assets.names, env.Memory());
        auto data = SharedPtr<AnimationGraphData>::TryMake(env.Memory(), env.Memory());
        if (!loaded || !data) {
            return SharedPtr<const AnimationGraphData>();
        }

        data.Value()->program = Move(loaded.Value());
        return SharedPtr<const AnimationGraphData>(Move(data.Value()));
    }

    // AddWeightOutput으로 만든 그래프의 무게다.
    float Weight() noexcept {
        if (!Compile()) {
            CHECK(false && "the graph did not compile");
            return 0.0f;
        }

        const auto data = Load();
        AnimationValueEvaluator evaluator(env.Memory());
        if (!data || !evaluator.Initialize(data)) {
            CHECK(false && "the program did not load");
            return 0.0f;
        }

        const AnimationPoseNode& blend = data->program->Poses()[1];
        evaluator.BeginUpdate(AnimationValueUpdate());
        evaluator.EvaluateInputs(blend);
        return evaluator.Value(blend.inputs[0]).AsFloat();
    }

    ToolsEnv& env;
    nodegraph::GraphDocument document;
    Array<AnimationGraphParameter> parameters;
    Array<AnimationGraphAssetInfo> assets;
    nodegraph::GraphDiagnosticList diagnostics;
    Array<uint8> program;
    uint64 nextId = 1;
};

} // namespace animation_graph_tools_test
