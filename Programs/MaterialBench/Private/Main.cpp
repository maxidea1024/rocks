#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Launch/EntryPoint.h>
#include <MaterialCompiler/MaterialSourceWriter.h>
#include <MaterialCompiler/MaterialTranslation.h>
#include <MaterialCompiler/MaterialTranslator.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <Platform/Clock.h>
#include <stdio.h>

// 머티리얼 번역 비용 측정 도구다(Docs/Design/MaterialEditor 11.5절). 편집기가 편집마다 하는 일인
// 그래프 번역과 셰이더 원문 쓰기를 노드 수를 바꿔 가며 잰다. 그래프는 카메라 벡터에서 시작해 Add와
// Multiply가 번갈아 앞의 두 값을 받는 사슬이라 모든 노드가 번역에 든다.
//
// 사용: MaterialBench
namespace rocks::material_bench {

namespace {

constexpr uint32 BenchNodeCounts[] = {100, 500, 2000};
constexpr uint32 BenchRepeats = 15;
constexpr Guid BenchAsset{0x4d42454e4348ull, 1};
constexpr Guid BenchGraph{0x4d42454e4348ull, 2};
constexpr uint64 BenchNodeIdHigh = 0x4d424e4f4445ull;
constexpr double NanosecondsToMilliseconds = 1e-6;

struct BenchNames {
    Name camera;
    Name add;
    Name multiply;
    Name output;
    Name pinA;
    Name pinB;
    Name result;
    Name emissive;

    bool Intern(NamePool& names) noexcept {
        const auto set = [&names](Name& out, StringView text) noexcept {
            auto name = names.TryIntern(text);
            if (!name) {
                return false;
            }

            out = name.Value();
            return true;
        };
        return set(camera, "Material.CameraVector") && set(add, "Material.Add") &&
               set(multiply, "Material.Multiply") &&
               set(output, material::MaterialOutputNodeTypeName) && set(pinA, "A") &&
               set(pinB, "B") && set(result, "Result") && set(emissive, "EmissiveColor");
    }
};

Guid NodeId(uint32 index) noexcept {
    return Guid{BenchNodeIdHigh, index + 1};
}

// 표본의 가운데 값이다(values의 순서를 바꾼다).
double MedianMilliseconds(Array<uint64>& values) noexcept {
    for (usize index = 1; index < values.Size(); ++index) {
        const uint64 value = values[index];
        usize at = index;
        for (; at > 0 && values[at - 1] > value; --at) {
            values[at] = values[at - 1];
        }

        values[at] = value;
    }

    return static_cast<double>(values[values.Size() / 2]) * NanosecondsToMilliseconds;
}

bool AddNode(Allocator& allocator, const material::MaterialNodeCatalog& catalog,
             nodegraph::Graph& graph, Guid id, Name type) noexcept {
    const material::MaterialNodeDefinition* definition = catalog.Find(type);
    if (definition == nullptr) {
        return false;
    }

    nodegraph::GraphNode node(allocator);
    node.id = id;
    node.type = type;
    node.typeSchemaVersion = 1;
    if (definition->propertiesSchema != nullptr) {
        auto bytes =
            nodegraph::NodePropertyWriter(allocator, definition->propertiesSchema()).Finish();
        if (!bytes || !node.properties.bytes.TryAppend(bytes.Value().View())) {
            return false;
        }
    }

    return graph.nodes.TryPushBack(Move(node)).IsOk();
}

bool AddEdge(nodegraph::Graph& graph, Guid from, Name fromPin, Guid to, Name toPin) noexcept {
    nodegraph::GraphEdge edge;
    edge.fromNode = from;
    edge.fromPin = fromPin;
    edge.toNode = to;
    edge.toPin = toPin;
    return graph.edges.TryPushBack(edge).IsOk();
}

// 노드 nodeCount개의 사슬과 결과 노드다. 첫 노드가 float3인 카메라 벡터다(Emissive 입력이 셋을
// 받는다).
bool BuildGraph(Allocator& allocator, const MaterialCookCatalog& catalog, NamePool& names,
                const BenchNames& bench, uint32 nodeCount,
                nodegraph::GraphDocument& document) noexcept {
    auto domain = names.TryIntern(material::MaterialDomainName);
    if (!domain) {
        return false;
    }

    document.domain = domain.Value();
    document.mainGraph = BenchGraph;
    nodegraph::Graph main(allocator);
    main.id = BenchGraph;
    main.role = nodegraph::GraphRole::Main;
    if (!AddNode(allocator, catalog.Catalog(), main, NodeId(0), bench.camera)) {
        return false;
    }

    for (uint32 index = 1; index < nodeCount; ++index) {
        const Guid id = NodeId(index);
        const Guid other = NodeId(index > 1 ? index - 2 : 0);
        if (!AddNode(allocator, catalog.Catalog(), main, id,
                     index % 2 == 0 ? bench.add : bench.multiply) ||
            !AddEdge(main, NodeId(index - 1), bench.result, id, bench.pinA) ||
            !AddEdge(main, other, bench.result, id, bench.pinB)) {
            return false;
        }
    }

    const Guid output = NodeId(nodeCount);
    return AddNode(allocator, catalog.Catalog(), main, output, bench.output) &&
           AddEdge(main, NodeId(nodeCount - 1), bench.result, output, bench.emissive) &&
           document.graphs.TryPushBack(Move(main)).IsOk();
}

bool Measure(Allocator& allocator, const MaterialCookCatalog& catalog, NamePool& names,
             const BenchNames& bench, uint32 nodeCount) noexcept {
    nodegraph::GraphDocument document(allocator);
    if (!BuildGraph(allocator, catalog, names, bench, nodeCount, document)) {
        printf("The %u node graph could not be built\n", nodeCount);
        return false;
    }

    const material::MaterialTraitsDesc traits{};
    const material::MaterialTranslationInput input{.document = document,
                                                   .catalog = catalog.Catalog(),
                                                   .names = names,
                                                   .traits = traits,
                                                   .asset = BenchAsset};
    Array<uint64> translating(allocator);
    Array<uint64> writing(allocator);
    usize irValues = 0;
    for (uint32 repeat = 0; repeat < BenchRepeats; ++repeat) {
        material::MaterialTranslation translation(allocator);
        const uint64 started = platform::MonotonicNanoseconds();
        auto translated = material::TranslateMaterial(allocator, input, translation);
        const uint64 between = platform::MonotonicNanoseconds();
        if (!translated || !translation.succeeded) {
            printf("The %u node graph could not be translated\n", nodeCount);
            for (const nodegraph::GraphDiagnostic& diagnostic : translation.diagnostics.items) {
                printf("  %.*s\n", static_cast<int>(diagnostic.message.View().ByteCount()),
                       diagnostic.message.View().Data());
            }

            return false;
        }

        material::MaterialGeneratedSource source(allocator);
        auto written = material::WriteMaterialSource(allocator, translation.module, traits,
                                                     BenchAsset, BenchGraph, source);
        const uint64 finished = platform::MonotonicNanoseconds();
        if (!written || !translating.TryPushBack(between - started) ||
            !writing.TryPushBack(finished - between)) {
            return false;
        }

        irValues = translation.module.Values().Size();
    }

    printf("nodes %5u, values %5zu: translate median %8.3f ms, write source median %8.3f ms\n",
           nodeCount, static_cast<size_t>(irValues), MedianMilliseconds(translating),
           MedianMilliseconds(writing));
    fflush(stdout);
    return true;
}

// 실행 본문이다(Launch 공통 실행 계층이 크래시 수집·명령줄 캡처 뒤 부른다).
int RunMain(launch::ApplicationContext&) noexcept {
    SystemAllocator allocator;
    NamePool names(allocator);
    if (!names.Initialize()) {
        return 2;
    }

    MaterialCookCatalog catalog(allocator, names);
    BenchNames bench;
    if (!catalog.Initialize() || !bench.Intern(names)) {
        printf("MaterialBench could not prepare the material nodes\n");
        return 2;
    }

    for (const uint32 count : BenchNodeCounts) {
        if (!Measure(allocator, catalog, names, bench, count)) {
            return 2;
        }
    }

    return 0;
}

// 무인 측정 도구다. 실패가 대화상자에서 멈추지 않게 OS·CRT 오류 대화상자를 끈다.
const launch::ApplicationDescription& Describe() noexcept {
    static constexpr launch::ApplicationDescription Description{
        .name = "MaterialBench",
        .kind = launch::ApplicationKind::Tool,
        .settings = {.suppressSystemErrorDialogs = true},
        .run = &RunMain};
    return Description;
}

} // namespace

} // namespace rocks::material_bench

ROCKS_IMPLEMENT_APPLICATION(rocks::material_bench::Describe)
