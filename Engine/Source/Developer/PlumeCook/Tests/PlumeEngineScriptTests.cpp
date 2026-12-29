#include "PlumeModuleBench.h"

#include <Base/InitializerList.h>
#include <Meta/GeneratedType.h>
#include <ObjectSerialization/StructRecord.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumeNodeKind.h>
#include <TestSupport/Test.h>

// PU4f1c 엔진 원본·golden 틀 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.14-Pu4fTests.ko.md PU4f1c): 고정 id 테이블의 모든 원본이 가져와지고 노출 버전이 테이블의
// 버전 id이며, SourceArt/Plume 아래 원본 목록이 테이블과 같고, 엔진 원본 전체에서 그래프·노드 id가
// 서로 다르고 모든 호출 노드의 대상이 테이블에 있다. golden 틀은 모르는 id를 ScriptNotFound로
// 알리고 원본을 읽지 못하면 실패한다(건너뛰지 않는다).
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
// Length Safe·Saturate Float 넷·Calculate Random Range Float·원뿔·Transform Stack Rotation 각 1 +
// Initialize Particle 23 — 스크립트 호출 21, 포트 호출 GetNumMeshes 2 + Random Point In Box 4 —
// 무작위 셋·Isolate Longest Vector Component 하나 + Shape Location 58 — 스크립트 호출 56, 포트 호출
// SampleCurve 2, NormalizedExecutionIndex 1.0은 펼쳐 호출이 아니다 — 06.12.19절 + Apply Rotation
// Vector 3 — Direction And Length Safe·Multiply Quaternion·Axis Angle To Quaternion 각 1,
// 06.12.20절 PU4f3b + Particle State 1 — Saturate Float, PU4f3c + Solve Forces and Velocity 6 —
// Drag Velocity·Direction And Length Safe 둘·Multiply Vector With Quaternion·Centimeter Meter
// Conversion·Apply Rotation Vector, PU4f3d + Scale Color 1 — 포트 호출 SampleColorCurve, Scale
// Sprite Size 2 — 포트 호출 SampleCurve·SampleVector2DCurve, 06.12.21절 PU4f4a + SubUV Animation 9
// — 스크립트 호출 Set Bool By Timer·Calculate Random Range Float·Integer 각 1, 포트 호출
// SampleCurve 2·GetSubUVDetails 4, 06.12.22절 PU4f4b + Random Range Float 1 — Get Random Info,
// Spawn Rate 1 — Random Range Float, Spawn Burst Instantaneous 1 — Calculate Random Range Float,
// 06.12.23절 PU4f5b + Emitter State 10 — Emitter Change State 9, 포트 호출 SampleCurve 1,
// 06.12.24절 PU4f5c + System State 5 — System Change State 5, 06.12.25절 PU4f5d + Export Particle
// Data To Blueprint 2 — Set Bool By Timer, 포트 호출 ExportParticleData 1, 09.15절 PU8f4 + 메시
// 표본 원본 37개 249 — 스크립트 호출 91, StaticMesh·SkeletalMesh 포트 호출 158, 09.21.14절 PU8g4f).
constexpr usize EngineScriptCallNodes = 458;
// 데이터 포트 함수 호출(스크립트 없이 함수 이름·포트 타입 — 06.12.17절 PU4f2d3·06.12.19절)의
// 함수·포트 타입 쌍과 쌍마다의 호출 수다(포트 타입은 엔진 포트 class 이름 — 렌더러 정보는 PU8f3부터
// SpriteRendererInfoPort·MeshRendererInfoPort, 09.14.8절). Initialize Particle 메시 수 2, Shape
// Location Lathe 곡선 2와 Scale Sprite Size Uniform Curve 1과 SubUV Animation Curve·재생 배율 커브
// 2와 Emitter State 생성 수 배율 커브 1, Scale Color 커브 1, Scale Sprite Size Non-Uniform Curve 1,
// SubUV Animation 렌더러 정보 4(Sprite·Mesh 각 2 — 두 쌍), Export Particle Data To Blueprint의
// Export 1(09.15절), 메시 표본 원본 37개의 StaticMesh·SkeletalMesh 포트 함수(09.21.14절 — 원본에서
// 센 값), Distance To Camera·Scale Attributes By Camera Distance의 Camera 포트 각 1(09.23.5절)이다.
struct EngineScriptPort {
    StringView function;
    StringView portType;
    usize calls;
};

constexpr EngineScriptPort EngineScriptPorts[] = {
    {"GetNumMeshes", "MeshRendererInfoPort", 2},
    {"SampleCurve", "CurvePort", 6},
    {"SampleColorCurve", "ColorCurvePort", 1},
    {"SampleVector2DCurve", "Vector2CurvePort", 1},
    {"GetSubUVDetails", "SpriteRendererInfoPort", 2},
    {"GetSubUVDetails", "MeshRendererInfoPort", 2},
    {"ExportParticleData", "ExportPort", 1},
    {"DeprecatedGetTriPosition", "StaticMeshPort", 1},
    {"DeprecatedGetTriPositionAndVelocityWS", "StaticMeshPort", 1},
    {"DeprecatedRandomTriCoord", "StaticMeshPort", 3},
    {"GetFilteredSocket", "StaticMeshPort", 1},
    {"GetFilteredTriangleAt", "StaticMeshPort", 1},
    {"GetPreSkinnedLocalBounds", "StaticMeshPort", 1},
    {"GetSectionTriangleAt", "StaticMeshPort", 1},
    {"GetSocketTransform", "StaticMeshPort", 2},
    {"GetSocketTransformWS", "StaticMeshPort", 1},
    {"GetSocketTransformWSInterpolated", "StaticMeshPort", 1},
    {"GetTriangle", "StaticMeshPort", 3},
    {"GetTriangleColor", "StaticMeshPort", 2},
    {"GetTriangleUV", "StaticMeshPort", 2},
    {"GetTriangleWS", "StaticMeshPort", 2},
    {"GetTriangleWSInterpolated", "StaticMeshPort", 1},
    {"GetVertex", "StaticMeshPort", 1},
    {"GetVertexColor", "StaticMeshPort", 1},
    {"GetVertexUV", "StaticMeshPort", 1},
    {"GetVertexWS", "StaticMeshPort", 1},
    {"IsValidTriangle", "StaticMeshPort", 1},
    {"RandomFilteredSocket", "StaticMeshPort", 1},
    {"RandomFilteredTriangle", "StaticMeshPort", 1},
    {"RandomSocket", "StaticMeshPort", 1},
    {"RandomTriangle", "StaticMeshPort", 3},
    {"RandomUnfilteredSocket", "StaticMeshPort", 1},
    {"RandomVertex", "StaticMeshPort", 1},
    {"GetFilteredBone", "SkeletalMeshPort", 4},
    {"GetFilteredBoneCount", "SkeletalMeshPort", 1},
    {"GetFilteredSocket", "SkeletalMeshPort", 4},
    {"GetFilteredSocketCount", "SkeletalMeshPort", 1},
    {"GetFilteredSocketOrBone", "SkeletalMeshPort", 2},
    {"GetFilteredTriangle", "SkeletalMeshPort", 2},
    {"GetFilteredVertex", "SkeletalMeshPort", 2},
    {"GetFilteredVertexCount", "SkeletalMeshPort", 1},
    {"GetPreSkinnedLocalBounds", "SkeletalMeshPort", 2},
    {"GetSkinnedBoneData", "SkeletalMeshPort", 3},
    {"GetSkinnedBoneDataInterpolated", "SkeletalMeshPort", 3},
    {"GetSkinnedBoneDataWS", "SkeletalMeshPort", 3},
    {"GetSkinnedBoneDataWSInterpolated", "SkeletalMeshPort", 3},
    {"GetSkinnedTriangleData", "SkeletalMeshPort", 4},
    {"GetSkinnedTriangleDataInterpolated", "SkeletalMeshPort", 4},
    {"GetSkinnedTriangleDataWS", "SkeletalMeshPort", 10},
    {"GetSkinnedTriangleDataWSInterpolated", "SkeletalMeshPort", 4},
    {"GetSkinnedVertexData", "SkeletalMeshPort", 3},
    {"GetSkinnedVertexDataWS", "SkeletalMeshPort", 9},
    {"GetTriColor", "SkeletalMeshPort", 5},
    {"GetTriCoordVertices", "SkeletalMeshPort", 2},
    {"GetTriUV", "SkeletalMeshPort", 9},
    {"GetTriangleData", "SkeletalMeshPort", 2},
    {"GetTriangleNeighbor", "SkeletalMeshPort", 1},
    {"GetUnfilteredBone", "SkeletalMeshPort", 2},
    {"GetVertexColor", "SkeletalMeshPort", 3},
    {"GetVertexData", "SkeletalMeshPort", 2},
    {"GetVertexUV", "SkeletalMeshPort", 3},
    {"RandomBone", "SkeletalMeshPort", 2},
    {"RandomFilteredBone", "SkeletalMeshPort", 3},
    {"RandomFilteredSocket", "SkeletalMeshPort", 3},
    {"RandomFilteredSocketOrBone", "SkeletalMeshPort", 2},
    {"RandomFilteredTriangle", "SkeletalMeshPort", 2},
    {"RandomFilteredVertex", "SkeletalMeshPort", 3},
    {"RandomTriCoord", "SkeletalMeshPort", 5},
    {"RandomTriangle", "SkeletalMeshPort", 4},
    {"RandomUnfilteredBone", "SkeletalMeshPort", 2},
    {"RandomVertex", "SkeletalMeshPort", 2},
    {"GetCameraPropertiesCPU/GPU", "CameraPort", 2},
};
constexpr usize EngineScriptPortCount = sizeof(EngineScriptPorts) / sizeof(EngineScriptPorts[0]);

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

// script·version이 고정 id 테이블의 한 줄인가.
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

// SourceArt/Plume 아래(하위 폴더 포함) 모든 .rplumescript가 테이블의 원본이고 테이블의 모든 원본이
// 그 목록에 있다 — 테이블에 빠뜨린 원본이 아래 원본 검사를 피하지 못한다.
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

// 테이블의 모든 원본이 가져와지고(노출 버전 = 테이블의 버전 id — Import가 본다) 엔진 원본 전체에서
// 그래프·노드 id가 서로 다르며 호출 노드(Plume.Call)의 script·scriptVersion이 테이블에 있다.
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
    usize portCalls[EngineScriptPortCount] = {};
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
                ++calls;
                // 포트 호출은 대상 스크립트가 없고, 함수·포트 타입이 아는 쌍 하나다.
                if (!properties.portType.IsNone()) {
                    CHECK(properties.script == AssetId{});
                    CHECK(properties.scriptVersion == Guid{});
                    bool known = false;
                    for (usize port = 0; port < EngineScriptPortCount; ++port) {
                        if (properties.function ==
                                bench.env.Intern(EngineScriptPorts[port].function) &&
                            properties.portType ==
                                bench.env.Intern(EngineScriptPorts[port].portType)) {
                            ++portCalls[port];
                            known = true;
                        }
                    }

                    CHECK(known);
                    continue;
                }

                CHECK(properties.function.IsNone());
                CHECK(EngineScriptListed(properties.script, properties.scriptVersion));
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
    // Quaternion 열둘, Yaw / Pitch / Roll 일곱, Quaternion 여섯 — PU4f2b2), Random Point In Box의
    // 넷(무작위 셋·Isolate 하나 — PU4f2e), Initialize Particle의
    // 스물셋(포트 호출 둘 — PU4f2d3), Shape Location의 쉰여덟(포트 호출 둘 — PU4f2f1), Apply
    // Rotation Vector의 셋(PU4f3b), Particle State의 SaturateFloat 하나(PU4f3c), Solve Forces and
    // Velocity의 여섯(PU4f3d), Scale Color의 하나와 Scale Sprite Size의 둘(포트 호출 — PU4f4a),
    // SubUV Animation의 아홉(스크립트 셋·포트 여섯 — PU4f4b), Random Range Float·Spawn Rate·Spawn
    // Burst Instantaneous 각 하나(PU4f5b), Export Particle Data To Blueprint의 둘(포트 호출 하나 —
    // PU8f4), 메시 표본 원본 37개의 249(PU8g4f), 카메라 거리 원본 둘의 여덟(각 넷 — 포트 호출 하나·
    // 스크립트 호출 셋, Get Camera Properties GPU는 호출 없음 — PU8h3)이다. 부르는 스크립트가
    // 들어오면 이 수가 는다.
    CHECK(calls == EngineScriptCallNodes);
    for (usize port = 0; port < EngineScriptPortCount; ++port) {
        CHECK(portCalls[port] == EngineScriptPorts[port].calls);
    }
}

// 원본을 읽지 못하거나 테이블의 버전 id가 원본과 다르면 가져오기 틀이 실패한다(건너뛰지 않는다).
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
