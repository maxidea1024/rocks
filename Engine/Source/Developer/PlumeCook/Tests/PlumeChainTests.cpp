#include "PlumeShapeLocationBench.h"
#include "PlumeSpawnExpected.h"
#include "PlumeUpdateExpected.h"

#include <Base/InitializerList.h>
#include <Plume/PlumeScriptRole.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// PU4f3e 사슬 golden이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.20-UpdateForceModules.ko.md "PU4f3e 사슬 golden"): 여러 엔진 모듈을 한 이미터에 이어 모듈
// 사이 값 흐름 다섯(Transient 누적, 생성 속성 → 갱신 모듈, 생성 단계 안 모듈 사이, 여러 프레임 위치
// 적분, 갱신 단계 seed 난수)을 여러 프레임 본다. 기대값은 모듈마다의 기대 함수
// (PlumeSpawnExpected.h·PlumeUpdateExpected.h·PlumeShapeLocationExpected.h)를 같은 차례로 엮고,
// 남은 행은 Particles.UniqueID로 기대 입자와 짝짓는다.
namespace rocks::plume_cook_test {

namespace {

namespace pct = plume_compiler_test;

// 프레임 수다(수명 최대 1.5 < 7 × 0.25 — 모든 행이 죽기 전에 끝나지 않는다).
constexpr usize ChainFrames = 7;

// 엔진 값이다(Shape Location 시험 값 SlValues에 더한다): Engine.Emitter.InstanceSeed·
// Engine.System.RandomSeed는 Emitter.RandomSeed(SlEmitterSeed)·Engine.System.TickCount
// (BoxTickCount)와 다르고 0이 아니다(비결정·결정 경로의 s3, s2 = TickCount 오류가 갈린다).
constexpr int32 ChainInstanceSeed = 0x3A9;
constexpr int32 ChainSystemSeed = 0x4C7;
static_assert(ChainInstanceSeed != SlEmitterSeed && ChainInstanceSeed != BoxTickCount &&
                  ChainSystemSeed != SlEmitterSeed && ChainSystemSeed != BoxTickCount &&
                  ChainInstanceSeed != ChainSystemSeed,
              "chain seeds must differ");

// 생성 모듈 값이다: Initialize Particle(수명 무작위 [0.3, 1.5] — 최소 > dt, 질량 직접 값 3 — 2의
// 거듭제곱이 아님, 위치 Direct Set — SimulationPosition과 다름), 행마다 다른 bench 속도, Add
// Velocity Linear 속도.
constexpr float ChainMass = 3.0f;
constexpr float ChainLifetimeMin = 0.3f;
constexpr float ChainLifetimeMax = 1.5f;
constexpr VmVec3 ChainIpPosition{{40.0f, -25.0f, 60.0f}};
constexpr VmVec3 ChainPositions[BenchRows] = {
    {{0.0f, 0.0f, 0.0f}}, {{10.0f, -5.0f, 2.0f}}, {{-3.0f, 7.0f, 100.0f}}};
constexpr VmVec3 ChainVelocities[BenchRows] = {
    {{100.0f, -50.0f, 20.0f}}, {{0.5f, 1.0f, -2.0f}}, {{-30.0f, 0.0f, 45.0f}}};
constexpr VmVec3 ChainAddVelocity{{12.0f, -7.5f, 31.0f}};
// Initialize Particle이 쓰지 않으면 Solve 질량·관성이다(Gravity가 Particles.Mass를 Value·연결
// 없는 핀으로 먼저 읽어 즉시 원소 1 — PUD116).
constexpr float ChainUnwrittenMass = 1.0f;

// 갱신 모듈 값이다: Drag(질량 반영), Solve 끌림 오프셋(Transient.DragLocalOffset 저장 값).
constexpr float ChainDrag = 1.5f;
constexpr float ChainRotationalDrag = 0.75f;
constexpr VmVec3 ChainDragOffset{{3.0f, -1.0f, 2.0f}};

constexpr StringView ChainIpCall = "InitializeParticle";
constexpr StringView ChainDragCall = "Drag";
constexpr StringView ChainSolveCall = "SolveForcesAndVelocity";
constexpr StringView ChainStateCall = "ParticleState";

constexpr StringView ChainUniqueIdName = "Particles.UniqueID";
constexpr StringView ChainPositionName = "Particles.Position";
constexpr StringView ChainVelocityName = "Particles.Velocity";
constexpr StringView ChainMassName = "Particles.Mass";
constexpr StringView ChainLifetimeName = "Particles.Lifetime";
constexpr StringView ChainAgeName = "Particles.Age";
constexpr StringView ChainNormalizedName = "Particles.NormalizedAge";
constexpr StringView ChainMaterialRandomName = "Particles.MaterialRandom";
constexpr StringView ChainDistanceName = "Particles.DistanceTraveled";
constexpr StringView ChainRotationalVelocityName = "Particles.RotationalVelocity";
constexpr StringView ChainOrientationName = "Particles.MeshOrientation";
constexpr StringView ChainPresolveVelocityName = "Particles.Presolve.Velocity";
constexpr StringView ChainPresolvePositionName = "Particles.Presolve.Position";
constexpr StringView ChainPresolveForceName = "Particles.Presolve.PhysicsForce";
constexpr StringView ChainForceOut = "Particles.ForceOut";
constexpr StringView ChainDragOut = "Particles.DragOut";
constexpr StringView ChainRotationalDragOut = "Particles.RotationalDragOut";

// 사슬 경우다.
struct ChainCase {
    // 이미터 결정성 마커다.
    bool determinism = false;
    // 생성 모듈 사슬(Initialize Particle → bench 속도 → Shape Location → Add Velocity)이다.
    // 거짓이면 생성은 bench 위치·속도 쓰기만 한다(질량을 쓰지 않는다).
    bool spawnModules = true;
    // 갱신 힘 사슬(Gravity → Drag → Solve — 회전·끌림 오프셋 켬)이다.
    bool forces = true;
    // 갱신 Particle State다(수명이 있어야 한다 — 생성 모듈 사슬만).
    bool particleState = true;
    // 갱신 Shape Location(Sphere Random)만 둔다(힘·Particle State 없음).
    bool updateShape = false;
};

// 입자 하나의 생성 값이다.
struct ChainSpawn {
    VmVec3 position;
    VmVec3 velocity;
    float mass = ChainUnwrittenMass;
    float lifetime = 0.0f;
    float materialRandom = 0.0f;
};

// 입자 하나의 한 프레임 뒤 기대 상태다.
struct ChainParticle {
    SolveParticle solve;
    PsParticle state;
    // 이 프레임을 돈 뒤 살아 있다(앞 프레임에 죽었으면 이 프레임은 돌지 않는다).
    bool alive = true;
    // 갱신 Shape Location 출력이다.
    SlExpected shape;
};

struct ChainExpected {
    ChainSpawn spawn[BenchRows];
    ChainParticle frames[ChainFrames][BenchRows];
    // bench가 방문 함수를 부르는 프레임 수다(남은 행이 0이 되면 멈춘다).
    usize visits = 0;
};

uint32 BenchChainValues(PlumeUniformSourceKind kind, StringView name, uint32 component) noexcept {
    if (kind == PlumeUniformSourceKind::Engine && component == 0) {
        if (name == "Engine.Emitter.InstanceSeed") {
            return static_cast<uint32>(ChainInstanceSeed);
        }

        if (name == "Engine.System.RandomSeed") {
            return static_cast<uint32>(ChainSystemSeed);
        }
    }

    return SlValues(kind, name, component);
}

IpCase ChainIp(bool determinism) noexcept {
    IpCase ip;
    ip.lifetimeMode = IpLifetimeRandom;
    ip.lifetimeRange[0] = ChainLifetimeMin;
    ip.lifetimeRange[1] = ChainLifetimeMax;
    ip.massMode = IpDirect;
    ip.mass = ChainMass;
    ip.positionMode = IpDirect;
    ip.position = ChainIpPosition;
    ip.determinism = determinism;
    return ip;
}

// Add Velocity Linear(행 row — 앞 속도는 bench 속도)다.
AvCase ChainAddVelocityCase(usize row) noexcept {
    AvCase av;
    av.velocity = ChainAddVelocity;
    av.prior = ChainVelocities[row];
    return av;
}

// Sphere Random 기본 입력이다(Shape Origin은 단계 기본값 — 생성은 앞 모듈 위치, 갱신은 소유자
// 위치).
SlSphereCase ChainSphere(const VmVec3& origin) noexcept {
    SlSphereCase sphere;
    sphere.origin = origin;
    return sphere;
}

// Solve 한 프레임 경우다: Gravity(기본 Gravity × 질량)·Drag(질량 반영, 이류 없음)가 쓴 Transient,
// 회전 해석기(static 속성)·끌림 오프셋 켬, 회전 힘은 쓰지 않음(binding 0).
SolveCase ChainSolveCase(float mass) noexcept {
    SolveCase solve;
    solve.rotationalAttribute = true;
    solve.dragOffset = true;
    solve.force = GravityForceOf(VmVec3{}, GravityDefault, mass);
    const DragTransients drag =
        DragExpectedOf(true, true, ChainDrag, ChainRotationalDrag, 0.0f, 0.0f);
    solve.drag = drag.linear;
    solve.ignoreMass = false;
    solve.advection = VmVec3{};
    solve.writeRotational = true;
    solve.rotationalForce = VmVec3{};
    solve.rotationalDrag = drag.rotational;
    solve.dragLocalOffset = ChainDragOffset;
    return solve;
}

// 생성 값 기대다. 비결정 사슬은 위치·수명·Material Random이 VM 난수라 자리 값을 넣는다(spawned가
// 실행 값으로 바꾼다 — 자리 수명은 최대라 probe를 모든 프레임에서 모은다).
void ChainSpawnExpected(const ChainCase& test, usize row, FunctionProbes& probes,
                        ChainSpawn& out) noexcept {
    out = ChainSpawn{};
    if (!test.spawnModules) {
        out.position = ChainPositions[row];
        out.velocity = ChainVelocities[row];
        return;
    }

    out.velocity = AvExpectedOf(ChainAddVelocityCase(row), probes, row).velocity;
    out.mass = ChainMass;
    if (!test.determinism) {
        out.position = ChainIpPosition;
        out.lifetime = ChainLifetimeMax;
        return;
    }

    // n 차례: Material Random(입구 평가) → 수명 Random → Shape Location Sphere 호출들.
    IpRandom random(row, SlEmitterSeed);
    const IpExpected ip = IpExpectedOf(ChainIp(true), IpExpected{}, random, probes);
    out.lifetime = ip.lifetime;
    out.materialRandom = ip.materialRandom;
    SlSeedBase seeds;
    seeds.particle = static_cast<int32>(row);
    seeds.callIdBase = RandomCallId(pct::SystemEmitterA, PlumeScriptRole::ParticleSpawn, 0);
    seeds.group = SlEmitterSeed;
    seeds.counterBase = random.counter;
    out.position = SlSphereOf(ChainSphere(ip.position), row, seeds, probes).particle;
}

// 갱신 기대값이다(생성 값 spawn에서 프레임마다).
void ChainUpdateExpected(const ChainCase& test, const ChainSpawn (&spawn)[BenchRows],
                         FunctionProbes& probes, ChainExpected& out) noexcept {
    bool entering[BenchRows] = {true, true, true};
    for (usize row = 0; row < BenchRows; ++row) {
        ChainParticle particle;
        particle.solve.position = spawn[row].position;
        particle.solve.velocity = spawn[row].velocity;
        particle.solve.mass = spawn[row].mass;
        particle.solve.inertia = spawn[row].mass;
        particle.state.lifetime = spawn[row].lifetime;
        for (usize frame = 0; frame < ChainFrames; ++frame) {
            if (!particle.alive) {
                out.frames[frame][row].alive = false;
                continue;
            }

            if (test.forces) {
                SolveStep(ChainSolveCase(particle.solve.mass), particle.solve, probes);
            }

            if (test.particleState) {
                PsStep(PsCase{}, frame, particle.state);
                particle.alive = particle.state.alive;
            }

            if (test.updateShape) {
                SlSeedBase seeds;
                seeds.particle = static_cast<int32>(row);
                seeds.callIdBase =
                    RandomCallId(pct::SystemEmitterA, PlumeScriptRole::ParticleUpdate, 0);
                seeds.group = test.determinism ? SlEmitterSeed : ChainInstanceSeed;
                particle.shape = SlSphereOf(ChainSphere(SlOwnerPosition), row, seeds, probes);
            }

            out.frames[frame][row] = particle;
        }
    }

    out.visits = 0;
    for (usize frame = 0; frame < ChainFrames; ++frame) {
        bool any = false;
        for (usize row = 0; row < BenchRows; ++row) {
            any = any || entering[row];
            entering[row] = out.frames[frame][row].alive;
        }

        if (!any) {
            break;
        }

        out.visits = frame + 1;
    }
}

// 생성 사슬이다.
void ChainSpawnBuild(BenchFunctionEmitter& function, const ChainCase& test) noexcept {
    if (!test.spawnModules) {
        BenchWriteVectors(function, ChainPositionName, "position", ChainPositions);
        BenchWriteVectors(function, ChainVelocityName, "vec3", ChainVelocities);
        return;
    }

    // Initialize Particle의 Ribbon 거리 binding이 읽는 이미터 속성이다.
    function.emitterSpawnName = IpDistanceName;
    function.emitterSpawnValue = IpDistanceTraveled;
    const IpCase ip = ChainIp(test.determinism);
    IpInputs(function.spawn, ChainIpCall, ip);
    function.spawn.Then(IpCall(function, ChainIpCall, ip));
    BenchWriteVectors(function, ChainVelocityName, "vec3", ChainVelocities);
    const Guid shape = SlShapeCall(function, SlShapeSphere, false);
    function.SetInt(shape, "Sphere Distribution", SlSphereRandom);
    function.SetInt(shape, "Hemisphere Angle Type", ConeNormalized);
    function.SetBool(shape, "Surface Only", false);
    SlFinishCall(function, shape);
    AvBuild(function, ChainAddVelocityCase(0));
}

// 갱신 힘 사슬이다(Solve 뒤 Transient를 probe 속성으로 옮긴다 — 0으로 되돌림을 본다).
void ChainForcesBuild(BenchFunctionEmitter& function) noexcept {
    BenchChain& update = function.update;
    update.WriteStatic("Particles.RotationalVelocityEnabled", "bool", pct::IntBytes({VmTrue}));
    update.WriteStatic("Particles.DragLocalOffsetEnabled", "bool", pct::IntBytes({VmTrue}));
    update.Then(BenchModuleCall(function.emitter.doc, "GravityForce",
                                BenchEntry(PlumeEngineScriptGravityForceId)));
    update.Write("Drag.Drag", "float", pct::FloatBytes({ChainDrag}));
    update.Write("Drag.Rotational Drag", "float", pct::FloatBytes({ChainRotationalDrag}));
    update.Write("Drag.Ignore Mass", "bool", pct::IntBytes({0}));
    const Guid drag = function.Call(ChainDragCall, PlumeEngineScriptDragId,
                                    {{"Source", "parameterMap"},
                                     {"Use Linear Drag", "bool", true},
                                     {"Use Rotational Drag", "bool", true}},
                                    {{"Dest", "parameterMap"}});
    function.SetBool(drag, "Use Linear Drag", true);
    function.SetBool(drag, "Use Rotational Drag", true);
    update.Then(drag);
    update.Write(
        "Transient.DragLocalOffset", "vec3",
        pct::FloatBytes({ChainDragOffset.v[0], ChainDragOffset.v[1], ChainDragOffset.v[2]}));
    const Guid solve = function.Call(ChainSolveCall, PlumeEngineScriptSolveForcesAndVelocityId,
                                     {{"Source", "parameterMap"},
                                      {"Clamp Velocity", "bool", true},
                                      {"Limit Acceleration", "bool", true},
                                      {"Rotational Solver Is Enabled", "bool", true},
                                      {"Write to Presolve Properties", "bool", true},
                                      {"Manually Enable Rotational Solver", "bool", true}},
                                     {{"Dest", "parameterMap"}});
    function.SetBool(solve, "Clamp Velocity", false);
    function.SetBool(solve, "Limit Acceleration", false);
    function.SetBool(solve, "Rotational Solver Is Enabled", true);
    function.SetBool(solve, "Write to Presolve Properties", true);
    function.SetBool(solve, "Manually Enable Rotational Solver", false);
    update.Then(solve);
    update.Copy("Transient.PhysicsForce", ChainForceOut, "vec3");
    update.Copy("Transient.PhysicsDrag", ChainDragOut, "float");
    update.Copy("Transient.PhysicsRotationalDrag", ChainRotationalDragOut, "float");
}

void ChainBuild(BenchFunctionEmitter& function, const ChainCase& test) noexcept {
    ChainSpawnBuild(function, test);
    if (test.forces) {
        ChainForcesBuild(function);
    }

    if (test.particleState) {
        const Guid state =
            function.Call(ChainStateCall, PlumeEngineScriptParticleStateId,
                          {{"Source", "parameterMap"},
                           {"Kill Particles When Lifetime Has Elapsed", "bool", true}},
                          {{"Dest", "parameterMap"}});
        function.SetBool(state, "Kill Particles When Lifetime Has Elapsed", true);
        function.update.Then(state);
    }

    if (test.updateShape) {
        const Guid shape = SlShapeCall(function, SlShapeSphere, false);
        function.SetInt(shape, "Sphere Distribution", SlSphereRandom);
        function.SetInt(shape, "Hemisphere Angle Type", ConeNormalized);
        function.SetBool(shape, "Surface Only", false);
        SlFinishCallIn(function.update, shape);
    }
}

bool ChainFloatsAt(pct::VmRun& run, StringView name, usize row, const float* expected,
                   usize count) noexcept {
    for (usize component = 0; component < count; ++component) {
        if (pct::FloatBits(run.OutFloat(name, static_cast<uint32>(component), row)) !=
            pct::FloatBits(expected[component])) {
            return false;
        }
    }

    return true;
}

bool ChainVectorAt(pct::VmRun& run, StringView name, usize row, const VmVec3& expected) noexcept {
    return ChainFloatsAt(run, name, row, expected.v, VmVector3);
}

bool ChainFloatAt(pct::VmRun& run, StringView name, usize row, float expected) noexcept {
    return ChainFloatsAt(run, name, row, &expected, 1);
}

VmVec3 ChainVectorOf(pct::VmRun& run, StringView name, usize row) noexcept {
    VmVec3 out;
    for (uint32 component = 0; component < VmVector3; ++component) {
        out.v[component] = run.OutFloat(name, component, row);
    }

    return out;
}

// 실행 행 index가 particle과 bit까지 같은가.
bool ChainRowIs(const ChainCase& test, pct::VmRun& run, usize index,
                const ChainParticle& particle) noexcept {
    bool same = true;
    if (test.forces) {
        const SolveParticle& solve = particle.solve;
        same = ChainVectorAt(run, ChainPositionName, index, solve.position) &&
               ChainVectorAt(run, ChainVelocityName, index, solve.velocity) &&
               ChainFloatAt(run, ChainDistanceName, index, solve.distance) &&
               ChainVectorAt(run, ChainRotationalVelocityName, index, solve.rotationalVelocity) &&
               ChainFloatsAt(run, ChainOrientationName, index, solve.orientation.v, VmVector4) &&
               ChainVectorAt(run, ChainPresolveVelocityName, index, solve.presolveVelocity) &&
               ChainVectorAt(run, ChainPresolvePositionName, index, solve.presolvePosition) &&
               ChainVectorAt(run, ChainPresolveForceName, index, solve.presolveForce) &&
               ChainVectorAt(run, ChainForceOut, index, solve.forceOut) &&
               ChainFloatAt(run, ChainDragOut, index, solve.dragOut) &&
               ChainFloatAt(run, ChainRotationalDragOut, index, solve.rotationalDragOut);
    }

    if (test.spawnModules) {
        same = same && ChainFloatAt(run, ChainMassName, index, ChainMass);
    } else if (test.forces) {
        // 아무 모듈도 질량을 쓰지 않으면 Gravity 핀 기본값 1이다(PUD116 — 관성도 1).
        same = same && ChainFloatAt(run, ChainMassName, index, ChainUnwrittenMass);
    }

    if (test.particleState) {
        same = same && ChainFloatAt(run, ChainLifetimeName, index, particle.state.lifetime) &&
               ChainFloatAt(run, ChainAgeName, index, particle.state.age) &&
               ChainFloatAt(run, ChainNormalizedName, index, particle.state.normalized);
    }

    if (test.updateShape) {
        same = same && ChainVectorAt(run, ChainPositionName, index, particle.shape.particle) &&
               ChainVectorAt(run, SlVectorName, index, particle.shape.vector);
    }

    return same;
}

void ChainPrintRow(pct::VmRun& run, usize frame, usize index, const ChainParticle& particle,
                   const VmVec3& expectedPosition) noexcept {
    const VmVec3 position = ChainVectorOf(run, ChainPositionName, index);
    const VmVec3 velocity = ChainVectorOf(run, ChainVelocityName, index);
    fprintf(stderr,
            "chain frame %u row %u (id %d): position %.9g %.9g %.9g (expected %.9g %.9g %.9g), "
            "velocity %.9g %.9g %.9g (%.9g %.9g %.9g)\n",
            static_cast<uint32>(frame), static_cast<uint32>(index),
            run.OutInt(ChainUniqueIdName, 0, index), position.v[0], position.v[1], position.v[2],
            expectedPosition.v[0], expectedPosition.v[1], expectedPosition.v[2], velocity.v[0],
            velocity.v[1], velocity.v[2], particle.solve.velocity.v[0],
            particle.solve.velocity.v[1], particle.solve.velocity.v[2]);
}

// 생성 실행이 기대 생성 값과 같은가(비결정 사슬은 위치·수명·Material Random을 실행에서 읽어
// spawn에 담고 수명 범위를 단언한다).
bool ChainSpawnedIs(const ChainCase& test, pct::VmRun& run,
                    ChainSpawn (&spawn)[BenchRows]) noexcept {
    bool same = true;
    for (usize row = 0; row < BenchRows; ++row) {
        ChainSpawn& wanted = spawn[row];
        same = same && run.OutInt(ChainUniqueIdName, 0, row) == static_cast<int32>(row);
        if (test.spawnModules && !test.determinism) {
            wanted.position = ChainVectorOf(run, ChainPositionName, row);
            wanted.lifetime = run.OutFloat(ChainLifetimeName, 0, row);
            wanted.materialRandom = run.OutFloat(ChainMaterialRandomName, 0, row);
            // 수명 전제: 무작위 범위 [0.3, 1.5] 안이다(최소 > dt — 프레임 0에 모두 산다, 최대 < 7 ×
            // dt — 프레임 수 안에 모두 죽는다). 실행 값이라 벗어나면 비교 실패로 적는다.
            same =
                same && wanted.lifetime >= ChainLifetimeMin && wanted.lifetime <= ChainLifetimeMax;
        }

        same = same && ChainVectorAt(run, ChainPositionName, row, wanted.position) &&
               ChainVectorAt(run, ChainVelocityName, row, wanted.velocity);
        if (test.spawnModules) {
            same = same && ChainFloatAt(run, ChainMassName, row, wanted.mass) &&
                   ChainFloatAt(run, ChainLifetimeName, row, wanted.lifetime) &&
                   ChainFloatAt(run, ChainMaterialRandomName, row, wanted.materialRandom);
        }
    }

    return same;
}

void ChainCheck(const ChainCase& test) noexcept {
    pct::Need(!test.particleState || test.spawnModules, "particle state needs spawned lifetimes");
    pct::Need(!test.updateShape || (!test.forces && !test.particleState),
              "update shape location runs alone");
    ChainExpected expected;
    BenchProbeSetup setup;
    setup.determinism = test.determinism;
    setup.values = BenchChainValues;
    const auto expect = [&](FunctionProbes& probes) noexcept {
        for (usize row = 0; row < BenchRows; ++row) {
            ChainSpawnExpected(test, row, probes, expected.spawn[row]);
        }

        ChainUpdateExpected(test, expected.spawn, probes, expected);
    };

    bool spawnMatches = false;
    bool probesKept = false;
    const auto spawned = [&](FunctionProbes& probes, pct::VmRun& run, usize born) noexcept {
        pct::Need(born == BenchRows, "chain spawn dropped rows");
        spawnMatches = ChainSpawnedIs(test, run, expected.spawn);
        // 실행 생성 값으로 갱신 기대값을 다시 계산한다(probe 입력은 생성 위치·수명에 기대지
        // 않으므로 새 probe를 찾지 않는다).
        ChainUpdateExpected(test, expected.spawn, probes, expected);
        probesKept = probes.Complete();
    };

    usize visited = 0;
    bool rowsMatch = true;
    bool died = false;
    const auto visit = [&](usize frame, pct::VmRun& run, usize alive) noexcept {
        visited = frame + 1;
        usize wanted = 0;
        for (usize row = 0; row < BenchRows; ++row) {
            wanted += expected.frames[frame][row].alive ? 1 : 0;
        }

        died = died || alive < BenchRows;
        rowsMatch = rowsMatch && alive == wanted;
        // 같은 id가 두 번 나오면 압축 결함이다(남은 행 수와 값이 맞아도 실패).
        bool seen[BenchRows] = {};
        for (usize index = 0; index < alive; ++index) {
            const int32 id = run.OutInt(ChainUniqueIdName, 0, index);
            if (id < 0 || static_cast<usize>(id) >= BenchRows || seen[static_cast<usize>(id)]) {
                rowsMatch = false;
                continue;
            }

            seen[static_cast<usize>(id)] = true;

            const ChainParticle& particle = expected.frames[frame][static_cast<usize>(id)];
            const bool same = particle.alive && ChainRowIs(test, run, index, particle);
            if (!same && rowsMatch) {
                ChainPrintRow(run, frame, index, particle,
                              test.updateShape ? particle.shape.particle : particle.solve.position);
            }

            rowsMatch = rowsMatch && same;
        }
    };

    BenchFramesWithProbes(
        setup, ChainFrames,
        [&](BenchFunctionEmitter& function) noexcept { ChainBuild(function, test); }, expect,
        spawned, visit);
    CHECK(spawnMatches);
    CHECK(probesKept);
    CHECK(rowsMatch);
    CHECK(visited == expected.visits);
    if (test.particleState) {
        // 수명 전제(Need)대로 한 행 이상 죽는다.
        CHECK(died);
    }
}

} // namespace

// 사슬 A(비결정): 생성 위치·수명·Material Random은 VM 난수라 생성 실행에서 읽고, 갱신
// Gravity → Drag → Solve → Particle State를 프레임마다 bit로 비교한다(남은 행은 UniqueID로
// 짝짓는다).
TEST(PlumeCook_ChainNonDeterministic) {
    ChainCase test;
    ChainCheck(test);
}

// 사슬 B(결정성): 생성 기대값도 엮는다 — Initialize Particle(Material Random → 수명 Random) →
// Shape Location의 Shape Origin = Initialize Particle 위치·CallID n 이어 세기 → Add Velocity가 앞
// 속도에 더함.
TEST(PlumeCook_ChainDeterministic) {
    ChainCase test;
    test.determinism = true;
    ChainCheck(test);
}

// 갱신 Shape Location(Sphere Random): 비결정 s3 = Engine.Emitter.InstanceSeed, 결정성 s3 =
// Emitter.RandomSeed, s1 = UniqueID·CallID 기준은 입자 갱신 — 입자마다 프레임 사이 같은 위치.
TEST(PlumeCook_ChainUpdateShapeLocation) {
    for (const bool determinism : {false, true}) {
        ChainCase test;
        test.determinism = determinism;
        test.spawnModules = false;
        test.forces = false;
        test.particleState = false;
        test.updateShape = true;
        ChainCheck(test);
    }
}

// Initialize Particle 없는 갱신 사슬: 질량은 Gravity 핀 기본값 1(즉시 원소)이고 Solve 관성 = 1,
// Particle State 없이 7프레임 모두 돈다.
TEST(PlumeCook_ChainWithoutInitializeParticle) {
    ChainCase test;
    test.spawnModules = false;
    test.particleState = false;
    ChainCheck(test);
}

} // namespace rocks::plume_cook_test
