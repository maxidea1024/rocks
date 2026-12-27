#pragma once

#include <AudioAssets/SoundPcm.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphValidation.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/StructRecord.h>
#include <Platform/Fatal.h>
#include <SoundGraph/SoundGraphModuleTypes.h>
#include <SoundGraph/SoundGraphProgramFormat.h>
#include <SoundGraph/SoundGraphRecords.generated.h>
#include <SoundGraph/SoundGraphRecords.h>
#include <SoundGraphTools/SoundGraphCatalog.h>
#include <SoundGraphTools/SoundGraphCompiler.h>
#include <TestSupport/Test.h>

// AU10f3 SoundGraphTools 시험 환경이다(Docs/Design/AudioSystem 3.57.17절): SoundGraph 타입을 등록한
// Registry(속성 Record 쓰기), NamePool, 노드 등록표와 등록한 catalog, 문서를 만드는 도우미.
namespace sound_graph_tools_test_env {

using namespace rocks;
using namespace rocks::soundgraph;

inline constexpr ContextId SoundToolsRegistryContext{0x534e44544f4f4c53ull, 1};
inline constexpr Guid SoundMainGraphId{0x534e444d41494e47ull, 1};
inline constexpr Guid SoundTestAssetId{0x534e444153534554ull, 7};
// 노드 id 상위 값이다(하위는 1부터 차례).
inline constexpr uint64 SoundNodeIdHigh = 0x534e444e4f444531ull;
inline constexpr float SoundRampStep = 1.0e-3f;
inline constexpr uint32 SoundClipFrames = 300;

// 타입 등록 Registry·NamePool·노드 등록표·catalog다(멤버 선언 순서가 수명 순서).
struct SoundToolsEnv {
    SoundToolsEnv() noexcept
        : types(allocator), modules(types, allocator), names(allocator),
          namesReady(names.Initialize().IsOk()),
          objects(allocator, types, SoundToolsRegistryContext, Options()),
          registry(allocator, names), catalog(allocator) {
        ready = namesReady && RegisterSoundGraphTypes(modules).IsOk() &&
                registry.Initialize().IsOk() && catalog.Register(registry, ModuleLease()).IsOk();
    }

    ~SoundToolsEnv() {
        CHECK(catalog.Unregister(registry).IsOk());
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(modules.Unregister().IsOk());
    }

    RegistryOptions Options() noexcept {
        RegistryOptions options;
        options.names = &names;
        return options;
    }

    Name Intern(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name();
    }

    template <class S>
    Array<uint8> Save(const S& value) noexcept {
        auto lease = types.AcquireValueType(GeneratedType<S>::Id(), TypeKind::Struct);
        if (!lease) {
            return Array<uint8>(allocator);
        }

        auto saved =
            SaveStructRecord(allocator, objects, objects.OwnerAccess(), lease.Value(), &value);
        return saved ? Move(saved.Value()) : Array<uint8>(allocator);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    bool namesReady = false;
    ObjectRegistry objects;
    nodegraph::NodeTypeRegistry registry;
    SoundGraphCatalog catalog;
    bool ready = false;
};

// 0, step, 2·step, … 인 mono clip이다.
inline SharedPtr<const SoundPcm> RampClip(Allocator& allocator) noexcept {
    auto made = SoundPcm::TryAllocate(allocator, 1, SoundClipFrames, audio::DefaultMixSampleRate);
    if (!made) {
        platform::Fatal("Sound graph tools test clip was not allocated");
    }

    Span<float> samples = made.Value()->MutableChannel(0);
    for (uint32 frame = 0; frame < SoundClipFrames; ++frame) {
        samples[frame] = static_cast<float>(frame) * SoundRampStep;
    }

    return SharedPtr<const SoundPcm>(Move(made.Value()));
}

// 주 그래프 하나인 Sound 문서다.
struct SoundDocument {
    explicit SoundDocument(SoundToolsEnv& environment) noexcept
        : env(environment), document(environment.allocator) {
        document.domain = env.Intern(SoundGraphDomainName);
        document.mainGraph = SoundMainGraphId;
        nodegraph::Graph graph(env.allocator);
        graph.id = SoundMainGraphId;
        ready = document.graphs.TryPushBack(Move(graph)).IsOk();
    }

    nodegraph::Graph& Graph(Guid id) noexcept {
        for (nodegraph::Graph& graph : document.graphs) {
            if (graph.id == id) {
                return graph;
            }
        }

        platform::Fatal("Sound graph tools test graph is missing");
    }

    // Clip Player는 속성 Record가 있어야 한다(3.65.2절). 비우면 기본값을 넣는다.
    Guid AddTo(Guid graph, StringView type, const Array<uint8>& properties,
               uint32 version = SoundDocumentNodeVersion) noexcept {
        if (properties.IsEmpty() && type.StartsWith("Sound.ClipPlayer.")) {
            const Array<uint8> defaults = env.Save(SoundClipPlayerProperties{});
            ready = ready && !defaults.IsEmpty();
            return AddRecord(graph, type, defaults, version);
        }

        return AddRecord(graph, type, properties, version);
    }

    // properties를 그대로 넣는다.
    Guid AddRecord(Guid graph, StringView type, const Array<uint8>& properties,
                   uint32 version = SoundDocumentNodeVersion) noexcept {
        const Guid id{SoundNodeIdHigh, ++nextId};
        nodegraph::GraphNode node(env.allocator);
        node.id = id;
        node.type = env.Intern(type);
        node.typeSchemaVersion = version;
        ready = node.properties.bytes.TryAppend(properties.View()).IsOk() &&
                Graph(graph).nodes.TryPushBack(Move(node)).IsOk() && ready;
        return id;
    }

    Guid Add(StringView type) noexcept {
        return AddTo(SoundMainGraphId, type, Array<uint8>(env.allocator));
    }

    Guid Add(StringView type, const Array<uint8>& properties) noexcept {
        return AddTo(SoundMainGraphId, type, properties);
    }

    // 그래프 입력 노드(이름·기본값)다.
    Guid AddInput(StringView type, StringView name, float value) noexcept {
        SoundGraphInputProperties properties(env.objects.ObjectAllocator());
        ready = properties.name.TryAssign(name).IsOk() && ready;
        properties.floatValue = value;
        properties.intValue = static_cast<int32>(value);
        return Add(type, env.Save(properties));
    }

    nodegraph::GraphNode* Find(Guid id) noexcept {
        for (nodegraph::Graph& graph : document.graphs) {
            for (nodegraph::GraphNode& node : graph.nodes) {
                if (node.id == id) {
                    return &node;
                }
            }
        }

        return nullptr;
    }

    void ConnectIn(Guid graph, Guid from, StringView fromPin, Guid to, StringView toPin) noexcept {
        nodegraph::GraphEdge edge;
        edge.fromNode = from;
        edge.fromPin = env.Intern(fromPin);
        edge.toNode = to;
        edge.toPin = env.Intern(toPin);
        ready = Graph(graph).edges.TryPushBack(edge).IsOk() && ready;
    }

    void Connect(Guid from, StringView fromPin, Guid to, StringView toPin) noexcept {
        ConnectIn(SoundMainGraphId, from, fromPin, to, toPin);
    }

    void SetValue(Guid node, StringView pin, const SoundPinValue& value) noexcept {
        nodegraph::GraphNode* target = Find(node);
        nodegraph::PinValueEntry entry(env.allocator);
        entry.pin = env.Intern(pin);
        const Array<uint8> bytes = env.Save(value);
        ready = target != nullptr && !bytes.IsEmpty() &&
                entry.value.bytes.TryAppend(bytes.View()).IsOk() &&
                target->inputDefaults.TryPushBack(Move(entry)).IsOk() && ready;
    }

    // 정규 순서로 맞추고 컴파일한다(stripEditorOnly는 쿠킹 컴파일 — 3.57.44절 f7a2).
    Result<SharedPtr<const SoundGraphProgram>>
    Compile(nodegraph::GraphDiagnosticList& diagnostics, Span<const Guid> clips,
            bool stripEditorOnly = false, Span<const Guid> modulators = {},
            Span<const Guid> parameters = {}, Span<const Guid> signalBuses = {}) noexcept {
        if (!nodegraph::CanonicalizeGraphDocument(document, nullptr, env.names, env.allocator)) {
            platform::Fatal("Sound graph tools test document was not canonicalized");
        }

        const SoundGraphCompileInput input{
            document,         env.registry,    env.catalog, env.names,  clips,
            SoundTestAssetId, stripEditorOnly, modulators,  parameters, signalBuses};
        return CompileSoundGraph(input, env.allocator, diagnostics);
    }

    SoundToolsEnv& env;
    nodegraph::GraphDocument document;
    uint64 nextId = 0;
    bool ready = false;
};

// 컴파일 결과(PCM 없는 clip 칸)를 byte로 쓰고 clip PCM 하나로 읽은 실행 프로그램이다.
inline SharedPtr<const SoundGraphProgram> Runnable(const SoundGraphProgram& program,
                                                   const SharedPtr<const SoundPcm>& clip,
                                                   Allocator& allocator) noexcept {
    Array<uint8> bytes(allocator);
    const SharedPtr<const SoundPcm> clips[] = {clip};
    auto read = WriteSoundGraphProgram(program, bytes)
                    ? ReadSoundGraphProgram(bytes.View(),
                                            Span<const SharedPtr<const SoundPcm>>(clips), allocator)
                    : Result<SharedPtr<const SoundGraphProgram>>::Failure(ErrorCode::OutOfMemory);
    if (!read) {
        platform::Fatal("Sound graph tools test program was not read back");
    }

    return read.Value();
}

// 진단 목록에 code가 있는가.
inline bool HasDiagnostic(const nodegraph::GraphDiagnosticList& diagnostics,
                          SoundGraphDiagnosticCode code,
                          nodegraph::GraphDiagnosticSeverity severity =
                              nodegraph::GraphDiagnosticSeverity::Error) noexcept {
    for (const nodegraph::GraphDiagnostic& diagnostic : diagnostics.items) {
        if (diagnostic.code == static_cast<uint32>(code) && diagnostic.severity == severity) {
            return true;
        }
    }

    return false;
}

} // namespace sound_graph_tools_test_env
