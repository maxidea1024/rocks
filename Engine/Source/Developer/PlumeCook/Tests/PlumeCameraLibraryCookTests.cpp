#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeFunctionBench.h"
#include "PlumeModuleBench.h"

#include <Plume/PlumeCompiledExternalData.h>
#include <Plume/PlumeCompiledScriptData.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeCompiler/PlumeUserParameterDecl.h>

// PU8h3 카메라 거리 원본 컴파일 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.23-Pu8hExternalPortAndIssues.ko.md 9.23.5절·9.23.7절 — PUD417). 엔진 라이브러리의 카메라 거리
// 동적 입력(Distance To Camera)과 모듈(Scale Attributes By Camera Distance)을 CPU 이미터 하나에
// 넣어 컴파일한다. 모듈의 카메라 포트 입력(Module.<이름> 맵 읽기 — 기본값이 없다)은 호출 별칭
// 칸(<호출>.<이름>)에 User 포트를 덮어 쓴다(UE 스택의 연결된 DI 입력 — 메시 라이브러리 시험과
// 같음). Emitter.SimulationTarget static switch가 CPU 가지(Camera 포트
// GetCameraPropertiesCPU/GPU)를 골라 GPU 가지의 Get Camera Properties GPU(Custom HLSL)는 컴파일되지
// 않는다.
namespace rocks::plume_cook_test {

namespace pct = plume_compiler_test;

namespace {

constexpr StringView ClCameraUser = "User.Camera";
constexpr StringView ClCameraType = "CameraPort";
constexpr StringView ClModuleCall = "ScaleAttributesByCameraDistance";
constexpr StringView ClModuleAlias = "ScaleAttributesByCameraDistance.Camera";
constexpr StringView ClInputCall = "DistanceToCamera";
constexpr StringView ClInputAlias = "DistanceToCamera.Camera Query";
constexpr StringView ClInputOutput = "NewOutput";
constexpr StringView ClDistanceName = "Particles.ClCameraDistance";
// CPU 가지의 Camera 포트 함수 이름이다.
constexpr StringView ClCpuFunction = "GetCameraPropertiesCPU/GPU";

// 시험 시스템이다: User.Camera 선언.
struct ClSystem {
    explicit ClSystem(ModuleBench& bench) noexcept : system(bench.env) {
        auto type = PlumeTypeRegistry::Find(ClCameraType);
        pct::Need(static_cast<bool>(type), "camera port type is not registered");
        user = {bench.env.Intern(ClCameraUser), type.Value()};
        system.userParameters = Span<const PlumeUserParameterDecl>(&user, 1);
    }

    pct::SystemDoc system;
    PlumeUserParameterDecl user;
};

// 생성이 쓰는 위치·sprite 크기다(모듈이 Particles.Position·Particles.Initial.SpriteSize를 읽는다).
void ClSpawnAttributes(BenchFunctionEmitter& function) noexcept {
    function.spawn.Write("Particles.Position", "position", pct::FloatBytes({100.0f, 0.0f, 0.0f}));
    function.spawn.Write("Particles.SpriteSize", "vec2", pct::FloatBytes({10.0f, 10.0f}));
}

} // namespace

TEST(PlumeCook_CameraLibraryCompiles) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    BenchFunctionEmitter function(bench);
    ClSpawnAttributes(function);
    // 동적 입력: 카메라 포트를 덮고 출력을 입자 속성에 쓴다.
    function.update.Copy(ClCameraUser, ClInputAlias, ClCameraType);
    const Guid input = function.Call(ClInputCall, PlumeEngineScriptDistanceToCameraId,
                                     {{"Source", "parameterMap"}}, {{ClInputOutput, "float"}});
    function.emitter.doc.Connect(function.update.node, function.update.pin, input, "Source");
    function.update.Store(input, ClInputOutput, ClDistanceName, "float");
    // 모듈: 카메라 포트를 덮고 잇는다.
    function.update.Copy(ClCameraUser, ClModuleAlias, ClCameraType);
    function.update.Then(
        BenchModuleCall(function.emitter.doc, ClModuleCall,
                        BenchEntry(PlumeEngineScriptScaleAttributesByCameraDistanceId)));
    ClSystem system(bench);
    BenchCompile compiled(function.Finish(false, false), system.system, function.Emitters());
    const bool expected = compiled.succeeded && compiled.messages.Size() == 0;
    if (!expected) {
        compiled.PrintMessages();
    }

    REQUIRE(expected);
    // CPU 가지가 골라졌다: 입자 갱신의 외부 함수가 모두 Camera 포트 GetCameraPropertiesCPU/GPU다
    // (동적 입력·모듈 — GPU 가지는 static switch가 뺀다).
    const PlumeCompiledScriptData& update = compiled.data.emitters[0].particleUpdate;
    REQUIRE(update.externals.Size() >= 1);
    for (const PlumeCompiledExternalData& external : update.externals) {
        REQUIRE(external.port < update.ports.Size());
        CHECK(external.function.View() == ClCpuFunction);
        CHECK(PlumeTypeRegistry::Name(update.ports[external.port].type) == ClCameraType);
    }
}

} // namespace rocks::plume_cook_test

#endif
