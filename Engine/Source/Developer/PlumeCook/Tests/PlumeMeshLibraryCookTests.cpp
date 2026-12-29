#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeFunctionBench.h"
#include "PlumeModuleBench.h"

#include <Base/InitializerList.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeCompiler/PlumeUserParameterDecl.h>

// PU8g4f 메시 표본 원본 컴파일 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.21.14-Pu8g4fEngineSourceLibrary.ko.md "시험" — PlumeCook 컴파일). 엔진 라이브러리의 메시 표본
// 모듈·동적 입력을 CPU 이미터 하나에 의존 차례대로 넣어 컴파일한다: 모듈의 메시 포트 입력
// (Module.<이름> 맵 읽기 — 기본값이 없다)은 호출 별칭 칸(<호출>.<이름>)에 User 포트를 덮어 쓴다(UE
// 스택의 연결된 DI 입력). 메시지는 폐기 호출 경고 둘(Sample Static Mesh Position Only·옛 Sample
// Skeletal Mesh Surface — PUD393)뿐이다. Find Skeletal Mesh Triangle Normal(Unexposed — 부르는 원본
// 없음)은 단계 그래프가 바로 부른다. Traverse Skeletal Mesh는 CPU에 없는 GetTriangleNeighbor 때문에
// 오류 하나다(UE도 CPU 이미터에서 결합이 없어 실패 — 9.21.9절, GPU 컴파일은 PU9). 따라가기 모듈의
// FailIfPreviouslyNotSet 속성(Particles.Previous.Position의 원본 Position,
// Particles.NextMeshTraversalPosition)은 앞서 설정되어야 하므로(UE UsedBeforeSet) 생성이 위치를
// 쓰고, Traverse를 뺀 사슬은 그 출력 칸을 bench 쓰기로 대신한다.
namespace rocks::plume_cook_test {

namespace pct = plume_compiler_test;

namespace {

// User 포트 이름과 포트 타입 이름이다(Initialize Mesh Reproduction Sprite는 User.Mesh를 바로
// 읽는다).
constexpr StringView MlStaticMeshUser = "User.SM";
constexpr StringView MlSkeletalMeshUser = "User.SK";
constexpr StringView MlMeshUser = "User.Mesh";
constexpr StringView MlStaticMeshType = "StaticMeshPort";
constexpr StringView MlSkeletalMeshType = "SkeletalMeshPort";
constexpr usize MlUserCount = 3;
constexpr usize MlDeprecatedCalls = 2;
// Traverse Skeletal Mesh가 쓰는 다음 위치 칸과 그 칸을 읽는 Apply의 갱신 모듈 차례다.
constexpr StringView MlTraversalPositionName = "Particles.NextMeshTraversalPosition";
constexpr usize MlApplyTraverseIndex = 3;
constexpr StringView MlPositionName = "Particles.Position";
constexpr StringView MlPositionType = "position";

// 무작위 static 둘(UE 호출 노드가 늘 가진 핀 — 기본값 0: Simulation Defaults·Spawn Only)이다.
// 무작위를 고르는 static switch 가지가 읽으므로 호출 핀이 있어야 한다.
constexpr BenchStaticValue MlRandomStatics[] = {
    {"Randomness Mode", PlumeRandomnessModeTypeName, 0},
    {"Random Evaluation", PlumeRandomnessEvaluationTypeName, 0},
};

// 모듈 호출 하나다: 호출 이름, 스크립트, 메시 포트 덮기 칸(<호출>.<이름> — 비면 덮지 않음)과 그
// User 포트·타입, static 핀.
struct MlModule {
    StringView call;
    AssetId script;
    StringView portAlias;
    StringView user;
    StringView type;
    Span<const BenchStaticValue> statics = {};
};

// 입자 생성 모듈이다(의존 차례 — Sample Static Mesh가 쓴 표본을 Static Mesh Velocity가 읽는다).
constexpr MlModule MlSpawnModules[] = {
    {"SampleStaticMesh", PlumeEngineScriptSampleStaticMeshId, "SampleStaticMesh.StaticMesh",
     MlStaticMeshUser, MlStaticMeshType, MlRandomStatics},
    {"SampleStaticMeshPositionOnly", PlumeEngineScriptSampleStaticMesh_PositionOnlyId,
     "SampleStaticMeshPositionOnly.StaticMesh", MlStaticMeshUser, MlStaticMeshType},
    {"StaticMeshVelocity", PlumeEngineScriptStaticMeshVelocityId, {}, {}, {}},
    {"StaticMeshLocation", PlumeEngineScriptStaticMeshLocationId, "StaticMeshLocation.Static Mesh",
     MlStaticMeshUser, MlStaticMeshType, MlRandomStatics},
    {"SkeletalMeshLocation", PlumeEngineScriptSkeletalMeshLocationId,
     "SkeletalMeshLocation.Skeletal Mesh", MlSkeletalMeshUser, MlSkeletalMeshType, MlRandomStatics},
    {"SampleSkeletalMeshSkeleton", PlumeEngineScriptSampleSkeletalMeshSkeletonId,
     "SampleSkeletalMeshSkeleton.Mesh", MlSkeletalMeshUser, MlSkeletalMeshType},
    {"SampleSkeletalMeshSurfaceOld", PlumeEngineScriptSampleSkeletalMeshSurfaceDeprecatedId,
     "SampleSkeletalMeshSurfaceOld.Skeletal Mesh", MlSkeletalMeshUser, MlSkeletalMeshType},
    {"SampleSkeletalMeshSurface", PlumeEngineScriptSampleSkeletalMeshSurfaceId,
     "SampleSkeletalMeshSurface.Mesh", MlSkeletalMeshUser, MlSkeletalMeshType},
    {"InitializeMeshReproductionSprite", PlumeEngineScriptInitialize_MeshReproductionSpriteId,
     "InitializeMeshReproductionSprite.Mesh", MlSkeletalMeshUser, MlSkeletalMeshType},
    {"InitializeTraverseSkeletalMesh",
     PlumeEngineScriptInitializeTraverseSkeletalMeshId,
     {},
     {},
     {}},
};

// 입자 갱신 모듈이다(Prepare → Apply — 따라가기 셋의 차례, Traverse는 따로 본다).
constexpr MlModule MlUpdateModules[] = {
    {"SampleSkeletalMesh", PlumeEngineScriptSampleSkeletalMeshId,
     "SampleSkeletalMesh.Skeletal Mesh", MlSkeletalMeshUser, MlSkeletalMeshType, MlRandomStatics},
    {"UpdateMeshReproductionSprite", PlumeEngineScriptUpdate_MeshReproductionSpriteId,
     "UpdateMeshReproductionSprite.Mesh", MlSkeletalMeshUser, MlSkeletalMeshType},
    {"PrepareTraverseSkeletalMesh", PlumeEngineScriptPrepareTraverseSkeletalMeshId, {}, {}, {}},
    {"ApplyTraverseSkeletalMeshUpdate",
     PlumeEngineScriptApplyTraverseSkeletalMeshUpdateId,
     {},
     {},
     {}},
};

// 동적 입력 호출 하나다: 호출 이름, 스크립트, 메시 포트 덮기 칸, User 포트·타입, 출력 이름·타입,
// 출력을 쓰는 입자 속성.
struct MlDynamicInput {
    StringView call;
    AssetId script;
    StringView portAlias;
    StringView user;
    StringView type;
    StringView output;
    StringView outputType;
    StringView attribute;
};

constexpr StringView MlTriCoordinateType = "PlumeMeshTriCoordinate";

constexpr MlDynamicInput MlDynamicInputs[] = {
    {"RandomTriCoordinateStaticMesh", PlumeEngineScriptRandomTriCoordinate_StaticMeshId,
     "RandomTriCoordinateStaticMesh.Static Mesh", MlStaticMeshUser, MlStaticMeshType,
     "Mesh Tri Coordinate", MlTriCoordinateType, "Particles.MlStaticTriCoordinate"},
    {"RandomTriCoordinateSkeletalMesh", PlumeEngineScriptRandomTriCoordinate_SkeletalMeshId,
     "RandomTriCoordinateSkeletalMesh.Skeletal Mesh", MlSkeletalMeshUser, MlSkeletalMeshType,
     "Mesh Tri Coordinate", MlTriCoordinateType, "Particles.MlSkeletalTriCoordinate"},
    {"GetVertexCount", PlumeEngineScriptGetVertexCountId, "GetVertexCount.Skeletal Mesh",
     MlSkeletalMeshUser, MlSkeletalMeshType, "VertexCount", "int", "Particles.MlVertexCount"},
    {"RandomSpecificBone", PlumeEngineScriptRandomSpecificBoneId, "RandomSpecificBone.Mesh",
     MlSkeletalMeshUser, MlSkeletalMeshType, "BoneIndex", "int", "Particles.MlRandomBone"},
    {"RandomSpecificSocket", PlumeEngineScriptRandomSpecificSocketId, "RandomSpecificSocket.Mesh",
     MlSkeletalMeshUser, MlSkeletalMeshType, "BoneIndex", "int", "Particles.MlRandomSocket"},
    {"SpecificBone", PlumeEngineScriptSpecificBoneId, "SpecificBone.Mesh", MlSkeletalMeshUser,
     MlSkeletalMeshType, "BoneIndex", "int", "Particles.MlSpecificBone"},
    {"SpecificSocket", PlumeEngineScriptSpecificSocketId, "SpecificSocket.Mesh", MlSkeletalMeshUser,
     MlSkeletalMeshType, "BoneIndex", "int", "Particles.MlSpecificSocket"},
};

// 이름 name의 포트 타입이다(EnginePlume 포트 — ModuleBench가 등록한다).
PlumeTypeId MlPortType(StringView name) noexcept {
    auto found = PlumeTypeRegistry::Find(name);
    plume_compiler_test::Need(static_cast<bool>(found), "mesh library port type is not registered");
    return found.Value();
}

// 시험 시스템이다: User.SM·User.SK·User.Mesh 선언.
struct MlSystem {
    explicit MlSystem(ModuleBench& bench) noexcept : system(bench.env) {
        users[0] = {bench.env.Intern(MlStaticMeshUser), MlPortType(MlStaticMeshType)};
        users[1] = {bench.env.Intern(MlSkeletalMeshUser), MlPortType(MlSkeletalMeshType)};
        users[2] = {bench.env.Intern(MlMeshUser), MlPortType(MlSkeletalMeshType)};
        system.userParameters = Span<const PlumeUserParameterDecl>(users);
    }

    plume_compiler_test::SystemDoc system;
    PlumeUserParameterDecl users[MlUserCount];
};

// chain에 모듈 호출을 잇는다(메시 포트 칸이 있으면 먼저 User 포트를 덮어 쓴다).
void MlAddModule(BenchChain& chain, const MlModule& module) noexcept {
    if (!module.portAlias.IsEmpty()) {
        chain.Copy(module.user, module.portAlias, module.type);
    }

    chain.Then(
        BenchModuleCallStatics(chain.doc, module.call, BenchEntry(module.script), module.statics));
}

// chain에 동적 입력 호출을 잇는다: 메시 포트를 덮고 호출 출력을 입자 속성에 쓴다.
void MlAddDynamicInput(BenchFunctionEmitter& function, BenchChain& chain,
                       const MlDynamicInput& input) noexcept {
    chain.Copy(input.user, input.portAlias, input.type);
    const Guid call = function.Call(input.call, input.script, {{"Source", "parameterMap"}},
                                    {{input.output, input.outputType}});
    function.emitter.doc.Connect(chain.node, chain.pin, call, "Source");
    chain.Store(call, input.output, input.attribute, input.outputType);
}

// Find Skeletal Mesh Triangle Normal을 단계 그래프에서 바로 부른다(User.SK, 삼각형 0 — 결과를 입자
// 속성에 쓴다).
void MlAddTriangleNormal(BenchFunctionEmitter& function, BenchChain& chain) noexcept {
    plume_compiler_test::ScriptDoc& doc = function.emitter.doc;
    const Guid call = function.Call(
        "FindSkeletalMeshTriangleNormal", PlumeEngineScriptFindSkeletalMeshTriangleNormalId,
        {{"Skeletal Mesh", MlSkeletalMeshType}, {"Triangle Index", "int"}},
        {{"Normal", "vec3"}, {"Triangle Center", "vec3"}, {"Valid", "bool"}});
    function.SetInt(call, "Triangle Index", 0);
    const Guid get = doc.MapGet({{MlSkeletalMeshUser, MlSkeletalMeshType}});
    doc.Connect(chain.node, chain.pin, get, "Source");
    doc.Connect(get, MlSkeletalMeshUser, call, "Skeletal Mesh");
    chain.Store(call, "Normal", "Particles.MlTriangleNormal", "vec3");
}

// 메시지 중 code가 아닌 것의 수다.
usize MlOtherMessages(const BenchCompile& compiled, PlumeCompileMessageCode code) noexcept {
    usize count = 0;
    for (const PlumeCompileMessageCode message : compiled.messages) {
        count += message != code ? 1u : 0u;
    }

    return count;
}

// code 메시지의 수다.
usize MlMessages(const BenchCompile& compiled, PlumeCompileMessageCode code) noexcept {
    return compiled.messages.Size() - MlOtherMessages(compiled, code);
}

} // namespace

TEST(PlumeCook_MeshLibraryCompiles) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    BenchFunctionEmitter function(bench);
    for (const MlModule& module : MlSpawnModules) {
        MlAddModule(function.spawn, module);
    }

    for (const MlDynamicInput& input : MlDynamicInputs) {
        MlAddDynamicInput(function, function.spawn, input);
    }

    MlAddTriangleNormal(function, function.spawn);
    const Span<const MlModule> updates(MlUpdateModules);
    for (usize index = 0; index < updates.Size(); ++index) {
        if (index == MlApplyTraverseIndex) {
            function.update.Write(MlTraversalPositionName, MlPositionType,
                                  pct::FloatBytes({0.0f, 0.0f, 0.0f}));
        }

        MlAddModule(function.update, updates[index]);
    }

    MlSystem system(bench);
    BenchCompile compiled(function.Finish(false, false), system.system, function.Emitters());
    const bool expected =
        compiled.succeeded &&
        MlMessages(compiled, PlumeCompileMessageCode::ScriptDeprecated) == MlDeprecatedCalls &&
        MlOtherMessages(compiled, PlumeCompileMessageCode::ScriptDeprecated) == 0;
    if (!expected) {
        compiled.PrintMessages();
    }

    CHECK(expected);
}

TEST(PlumeCook_MeshLibraryTraverseNeedsGpu) {
    // Traverse Skeletal Mesh의 GetTriangleNeighbor는 CPU 포트 함수가 없어 오류 하나다(실패 컴파일).
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    BenchFunctionEmitter function(bench);
    function.spawn.Write(MlPositionName, MlPositionType, pct::FloatBytes({0.0f, 0.0f, 0.0f}));
    MlAddModule(function.spawn, MlSpawnModules[9]);
    MlAddModule(function.update, MlUpdateModules[2]);
    MlAddModule(function.update,
                MlModule{"TraverseSkeletalMesh", PlumeEngineScriptTraverseSkeletalMeshId,
                         "TraverseSkeletalMesh.Skeletal Mesh", MlSkeletalMeshUser,
                         MlSkeletalMeshType});
    MlSystem system(bench);
    BenchCompile compiled(function.Finish(false, false), system.system, function.Emitters());
    CHECK(!compiled.succeeded);
    usize errors = 0;
    for (usize index = 0; index < compiled.messages.Size(); ++index) {
        if (PlumeCompileMessageSeverity(compiled.messages[index]) == PlumeCompileSeverity::Error) {
            ++errors;
            CHECK(compiled.subjects[index].View().Contains("GetTriangleNeighbor",
                                                           StringComparison::CaseSensitive));
        }
    }

    if (errors != 1) {
        compiled.PrintMessages();
    }

    CHECK(errors == 1);
}

} // namespace rocks::plume_cook_test

#endif
