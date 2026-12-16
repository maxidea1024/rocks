#include "PlumeModuleBench.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// PU4f1c Gravity Force
// golden이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.13-BasicModules.ko.md "첫 모듈
// Gravity Force", 시험 목록 06.12.14절): 엔진 원본 Modules/Update/Forces/GravityForce를 가져와
// 이미터 입자 갱신(과 생성)에 부르고, 결과 형식을 쓰고 읽어 돌린 Transient.PhysicsForce(시험 모듈이
// Particles.Probe에 옮김)를 float로 같은 차례(곱 다음 덧셈)로 계산한 값과 bit로 비교한다. 질량은
// 입자 생성이 (Engine.ExecIndex + 1) × 0.5로 쓴다(0.5·1·1.5).
namespace rocks::plume_cook_test {

namespace {

constexpr usize GravityComponents = 3;
constexpr float GravityDefault[GravityComponents] = {0.0f, 0.0f, -980.0f};
constexpr float GravityLive[GravityComponents] = {1.0f, -2.0f, 4.0f};
constexpr float GravityPrior[GravityComponents] = {10.0f, 20.0f, 30.0f};
// 질량 = (ExecIndex + GravityMassBase) × GravityMassStep이다.
constexpr float GravityMassBase = 1.0f;
constexpr float GravityMassStep = 0.5f;
// 아무 모듈도 질량을 쓰지 않으면 Gravity Force의 Particles.Mass 읽기 핀 기본값이다.
constexpr float GravityUnwrittenMass = 1.0f;
constexpr StringView GravityUpdateCall = "GravityForce";
constexpr StringView GravitySpawnCall = "SpawnGravity";
constexpr StringView GravityLiveName = "Constants.A.GravityForce.Gravity";

// golden 경우다.
struct GravityCase {
    // 입자 생성이 질량을 쓴다(거짓이면 PU4f1b대로 속성이 되고 생성이 핀 기본값 1을 쓴다).
    bool writeMass = true;
    // 입자 갱신이 Gravity Force 앞에서 Transient.PhysicsForce를 쓴다.
    bool priorForce = false;
    // 입자 생성에도 Gravity Force를 넣는다(결과는 Particles.SpawnProbe).
    bool inSpawn = false;
    // 갱신 호출의 즉시 상수 Gravity를 형식 위에서 GravityLive로 바꾼다.
    bool live = false;
};

const PlumeEngineScriptEntry& GravityEntry() noexcept {
    return BenchEntry(PlumeEngineScriptGravityForceId);
}

// Particles.Mass = (Engine.ExecIndex + Local.One) × Local.Half를 사슬에 더한다.
void GravityWriteMass(BenchChain& chain) noexcept {
    plume_compiler_test::ScriptDoc& doc = chain.doc;
    const Guid get =
        doc.MapGet({{"Engine.ExecIndex", "int"}, {"Local.One", "float"}, {"Local.Half", "float"}});
    doc.SetValue(get, "Local.One Default", plume_compiler_test::FloatBytes({GravityMassBase}));
    doc.SetValue(get, "Local.Half Default", plume_compiler_test::FloatBytes({GravityMassStep}));
    const Guid add = doc.Op("Numeric::Add");
    const Guid mul = doc.Op("Numeric::Mul");
    const Guid set = doc.MapSet({{"Particles.Mass", "float"}});
    doc.Connect(chain.node, chain.pin, get, "Source");
    doc.Connect(get, "Engine.ExecIndex", add, "A");
    doc.Connect(get, "Local.One", add, "B");
    doc.Connect(add, "Result", mul, "A");
    doc.Connect(get, "Local.Half", mul, "B");
    doc.Connect(mul, "Result", set, "Particles.Mass");
    chain.Then(set);
}

// 행 row의 질량 기대값이다.
float GravityMass(const GravityCase& test, usize row) noexcept {
    return test.writeMass ? (static_cast<float>(row) + GravityMassBase) * GravityMassStep
                          : GravityUnwrittenMass;
}

// run의 name(vec3) 행 row가 prior + gravity × mass와 bit까지 같은가.
bool GravityForceIs(plume_compiler_test::VmRun& run, StringView name, usize row,
                    const float* gravity, const float* prior, float mass) noexcept {
    for (usize component = 0; component < GravityComponents; ++component) {
        const float product = gravity[component] * mass;
        const float expected = (prior != nullptr ? prior[component] : 0.0f) + product;
        if (plume_compiler_test::FloatBits(
                run.OutFloat(name, static_cast<uint32>(component), row)) !=
            plume_compiler_test::FloatBits(expected)) {
            return false;
        }
    }

    return true;
}

void GravityCheck(const GravityCase& test) noexcept {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    plume_compiler_test::SystemEmitterDoc emitter(bench.env);
    emitter.Pass(emitter.emitterSpawn);
    emitter.Pass(emitter.emitterUpdate);
    BenchChain spawn(emitter.doc, emitter.map);
    if (test.writeMass) {
        GravityWriteMass(spawn);
    }

    if (test.inSpawn) {
        spawn.Then(BenchModuleCall(emitter.doc, GravitySpawnCall, GravityEntry()));
        spawn.Copy("Transient.PhysicsForce", "Particles.SpawnProbe", "vec3");
    }

    spawn.End(emitter.particleSpawn);
    BenchChain update(emitter.doc, emitter.map);
    const Array<uint8> prior =
        plume_compiler_test::FloatBytes({GravityPrior[0], GravityPrior[1], GravityPrior[2]});
    if (test.priorForce) {
        update.Write("Transient.PhysicsForce", "vec3", prior);
    }

    update.Then(BenchModuleCall(emitter.doc, GravityUpdateCall, GravityEntry()));
    update.Copy("Transient.PhysicsForce", "Particles.Probe", "vec3");
    update.End(emitter.particleUpdate);

    plume_compiler_test::SystemDoc system(bench.env);
    const PlumeSystemCompileEmitter emitters[] = {
        emitter.Entry(0, plume_compiler_test::SystemEmitterA)};
    const Array<uint8> live =
        plume_compiler_test::FloatBytes({GravityLive[0], GravityLive[1], GravityLive[2]});
    const PlumeCompileConstant values[] = {{GravityLiveName, PlumeTypes::Vec3, live.View()}};
    BenchCompile compiled(bench, system, emitters,
                          test.live ? Span<const PlumeCompileConstant>(values)
                                    : Span<const PlumeCompileConstant>());
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    BenchExecution run(compiled.data);
    const float* gravity = test.live ? GravityLive : GravityDefault;
    for (usize row = 0; row < BenchRows; ++row) {
        const float mass = GravityMass(test, row);
        CHECK(plume_compiler_test::FloatBits(run.particleUpdate.OutFloat(
                  "Particles.Mass", 0, row)) == plume_compiler_test::FloatBits(mass));
        CHECK(GravityForceIs(run.particleUpdate, "Particles.Probe", row, gravity,
                             test.priorForce ? GravityPrior : nullptr, mass));
        if (test.inSpawn) {
            CHECK(GravityForceIs(run.particleUpdate, "Particles.SpawnProbe", row, GravityDefault,
                                 nullptr, mass));
        }
    }
}

} // namespace

// 질량 셋(0.5·1·1.5)에 기본 Gravity (0, 0, -980)이 곱해진다(앞 힘 없음 — 읽기 규칙 7의 0).
TEST(PlumeCook_GravityForceDefault) {
    GravityCheck({});
}

// 즉시 상수 Gravity를 형식 위에서 바꾸면 재컴파일 없이 그 값이 곱해진다.
TEST(PlumeCook_GravityForceLiveConstant) {
    GravityCase test;
    test.live = true;
    GravityCheck(test);
}

// 앞 모듈이 Transient.PhysicsForce를 쓰면 그 값에 더한다.
TEST(PlumeCook_GravityForceAddsToPriorForce) {
    GravityCase test;
    test.priorForce = true;
    GravityCheck(test);
}

// 입자 생성과 갱신 두 단계에 넣으면 단계마다 따로 더한다(Transient는 단계 밖으로 나가지 않는다).
TEST(PlumeCook_GravityForceInSpawnAndUpdate) {
    GravityCase test;
    test.inSpawn = true;
    GravityCheck(test);
}

// 두 호출 이름의 즉시 상수는 섞이지 않는다: 갱신 호출(GravityForce)만 값을 입히면 생성
// 호출(SpawnGravity)은 기본 Gravity를 곱한다.
TEST(PlumeCook_GravityForceLiveConstantPerCall) {
    GravityCase test;
    test.inSpawn = true;
    test.live = true;
    GravityCheck(test);
}

// 아무 모듈도 질량을 쓰지 않으면 질량은 속성이 되고 입자 생성이 핀 기본값 1을 쓴다(PU4f1b).
TEST(PlumeCook_GravityForceUnwrittenMass) {
    GravityCase test;
    test.writeMass = false;
    GravityCheck(test);
}

} // namespace rocks::plume_cook_test
