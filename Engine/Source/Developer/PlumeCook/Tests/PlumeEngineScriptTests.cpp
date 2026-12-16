#include "PlumeModuleBench.h"

#include <Base/InitializerList.h>
#include <Meta/GeneratedType.h>
#include <ObjectSerialization/StructRecord.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumeNodeKind.h>
#include <TestSupport/Test.h>

// PU4f1c 엔진 원본·golden 틀 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.14-Pu4fTests.ko.md PU4f1c): 고정 id 표의 모든 원본이 가져와지고 노출 버전이 표의 버전
// id이며, SourceArt/Plume 아래 원본 목록이 표와 같고, 엔진 원본 전체에서 그래프·노드 id가 서로
// 다르고 모든 호출 노드의 대상이 표에 있다. golden 틀은 모르는 id를 ScriptNotFound로 알리고 원본을
// 읽지 못하면 실패한다(건너뛰지 않는다).
namespace rocks::plume_cook_test {

namespace {

constexpr StringView EngineScriptMissingSource = "SourceArt/Plume/Missing.rplumescript";
constexpr StringView EngineScriptSourceFolder = "SourceArt/Plume";
constexpr StringView EngineScriptMissingFolder = "SourceArt/Plume/Missing";
constexpr StringView EngineScriptSourceExtension = ".rplumescript";
constexpr AssetId EngineScriptUnknownId{Guid{0x504c434f4f4b554eull, 1}};
// 엔진 원본 전체의 호출 노드 수다(Bool 1 + Unit Vector 8 + Transform Vector·Position 각 1 + Gravity
// 1 + Make Quaternion From 3 Basis Vectors 1 + Transform Stack Rotation 37 + Normalize Distance
// Range 2 + Distance Based Falloff 1 + Calculate Random Point In Cone Sphere Intersection 10 + Add
// Velocity 11 — Transform Vector·Calculate Random Unit Vector·Distance Based Falloff·Direction And
// Length Safe·Saturate Float 넷·Calculate Random Range Float·원뿔·Transform Stack Rotation 각 1).
constexpr usize EngineScriptCallNodes = 74;

// ids에 id가 이미 있는가(없으면 더한다).
bool EngineScriptSeen(Array<Guid>& ids, Guid id) noexcept {
    for (const Guid seen : ids) {
        if (seen == id) {
            return true;
        }
    }

    plume_compiler_test::Need(ids.TryPushBack(id).IsOk(), "id list failed");
    return false;
}

// script·version이 고정 id 표의 한 줄인가.
bool EngineScriptListed(AssetId script, Guid version) noexcept {
    for (const PlumeEngineScriptEntry& entry : PlumeEngineScripts) {
        if (entry.id == script && entry.versionId == version) {
            return true;
        }
    }

    return false;
}

// paths에 path가 있는가.
bool EngineScriptPathListed(const Array<String>& paths, StringView path) noexcept {
    for (const String& listed : paths) {
        if (listed.View() == path) {
            return true;
        }
    }

    return false;
}

} // namespace

// SourceArt/Plume 아래(하위 폴더 포함) 모든 .rplumescript가 표의 원본이고 표의 모든 원본이 그
// 목록에 있다 — 표에 빠뜨린 원본이 아래 원본 검사를 피하지 못한다.
TEST(PlumeCook_EngineScriptSourceList) {
    plume_compiler_test::ScriptEnv env;
    Array<String> sources(env.allocator);
    REQUIRE(BenchListEngineFiles(EngineScriptSourceFolder, EngineScriptSourceExtension,
                                 env.allocator, sources));
    CHECK(sources.Size() == sizeof(PlumeEngineScripts) / sizeof(PlumeEngineScripts[0]));
    for (const String& source : sources) {
        bool listed = false;
        for (const PlumeEngineScriptEntry& entry : PlumeEngineScripts) {
            listed = listed || entry.sourcePath == source.View();
        }

        CHECK(listed);
    }

    for (const PlumeEngineScriptEntry& entry : PlumeEngineScripts) {
        CHECK(EngineScriptPathListed(sources, entry.sourcePath));
    }

    Array<String> missing(env.allocator);
    CHECK(!BenchListEngineFiles(EngineScriptMissingFolder, EngineScriptSourceExtension,
                                env.allocator, missing));
}

// 표의 모든 원본이 가져와지고(노출 버전 = 표의 버전 id — Import가 본다) 엔진 원본 전체에서
// 그래프·노드 id가 서로 다르며 호출 노드(Plume.Call)의 script·scriptVersion이 표에 있다.
TEST(PlumeCook_EngineScriptSources) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    CHECK(bench.Count() == sizeof(PlumeEngineScripts) / sizeof(PlumeEngineScripts[0]));
    Array<Guid> graphs(bench.env.allocator);
    Array<Guid> nodes(bench.env.allocator);
    auto lease = bench.env.types.AcquireValueType(GeneratedType<PlumeCallNodeProperties>::Id(),
                                                  TypeKind::Struct);
    REQUIRE(static_cast<bool>(lease));
    const Name call = bench.env.Intern(PlumeNodeTypeName(PlumeNodeKind::Call));
    usize calls = 0;
    for (usize index = 0; index < bench.Count(); ++index) {
        for (const nodegraph::Graph& graph : bench.Graph(index).graphs) {
            CHECK(!EngineScriptSeen(graphs, graph.id));
            for (const nodegraph::GraphNode& node : graph.nodes) {
                CHECK(!EngineScriptSeen(nodes, node.id));
                if (node.type != call) {
                    continue;
                }

                PlumeCallNodeProperties properties(bench.env.allocator);
                REQUIRE(static_cast<bool>(LoadStructRecord(
                    bench.env.allocator, bench.env.objects, bench.env.objects.OwnerAccess(),
                    node.properties.bytes.View(), lease.Value(), &properties)));
                CHECK(EngineScriptListed(properties.script, properties.scriptVersion));
                ++calls;
            }
        }
    }

    CHECK(!graphs.IsEmpty());
    CHECK(nodes.Size() >= graphs.Size());
    // 호출 노드는 Calculate Random Bool의 Integer 호출 하나, Calculate Random Unit Vector의 여덟
    // 개(Range·Float 각 넷 — 06.12.15절 PU4f2a), Transform Vector·Position의 Transform Base 호출
    // 각 하나와 Gravity Force의 Transform Vector 호출 하나(PU4f2b1), Make Quaternion From 3 Basis
    // Vectors의 Matrix To Quaternion 호출 하나와 Transform Stack Rotation의 서른일곱 개(모드별
    // Transform Vector 넷, Axis Angle 여덟, 벡터 넷 × 사원수 모드 셋의 Multiply Vector With
    // Quaternion 열둘, Yaw / Pitch / Roll 일곱, Quaternion 여섯 — PU4f2b2)다. 부르는 스크립트가
    // 들어오면 이 수가 는다.
    CHECK(calls == EngineScriptCallNodes);
}

// 원본을 읽지 못하거나 표의 버전 id가 원본과 다르면 가져오기 틀이 실패한다(건너뛰지 않는다).
TEST(PlumeCook_ModuleBenchRejectsMissingSource) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    Array<uint8> bytes(bench.env.allocator);
    CHECK(!BenchReadEngineFile(EngineScriptMissingSource, bench.env.allocator, bytes));
    PlumeEngineScriptEntry missing = PlumeEngineScripts[0];
    missing.sourcePath = EngineScriptMissingSource;
    CHECK(!bench.Import(missing));
    PlumeEngineScriptEntry wrongVersion = PlumeEngineScripts[0];
    wrongVersion.versionId = Guid{0x504c434f4f4b5652ull, 1};
    CHECK(!bench.Import(wrongVersion));
    CHECK(bench.Count() == 0);
    CHECK(bench.Import(PlumeEngineScripts[0]));
    CHECK(bench.Count() == 1);
}

// 해석기가 모르는 id(또는 다른 버전)를 부르면 ScriptNotFound 메시지다.
TEST(PlumeCook_ModuleBenchUnknownScript) {
    for (const bool wrongVersion : {false, true}) {
        ModuleBench bench;
        REQUIRE(bench.ready);
        REQUIRE(bench.ImportAll());
        plume_compiler_test::SystemEmitterDoc emitter(bench.env);
        emitter.Pass(emitter.emitterSpawn);
        emitter.Pass(emitter.emitterUpdate);
        emitter.Pass(emitter.particleSpawn);
        PlumeEngineScriptEntry target = BenchEntry(PlumeEngineScriptGravityForceId);
        if (wrongVersion) {
            target.versionId = Guid{0x504c434f4f4b5652ull, 2};
        } else {
            target.id = EngineScriptUnknownId;
        }

        BenchChain update(emitter.doc, emitter.map);
        update.Then(BenchModuleCall(emitter.doc, "Unknown", target));
        update.End(emitter.particleUpdate);
        plume_compiler_test::SystemDoc system(bench.env);
        const PlumeSystemCompileEmitter emitters[] = {
            emitter.Entry(0, plume_compiler_test::SystemEmitterA)};
        BenchCompile compiled(bench, system, emitters);
        CHECK(!compiled.succeeded);
        CHECK(compiled.Has(PlumeCompileMessageCode::ScriptNotFound));
    }
}

} // namespace rocks::plume_cook_test
