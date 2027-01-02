#include "PlumeEmitterExpected.h"
#include "PlumeEmitterStateExpected.h"
#include "PlumeSpawnExpected.h"
#include "PlumeUpdateExpected.h"

#include <Base/InitializerList.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeLibraryEnums.h>
#include <Plume/PlumeSimulationHost.h>
#include <Plume/PlumeSystemInstance.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// PU5b3 호스트 golden이다(Docs/Design/Plume/08-Simulation/08.16-Pu5bSimulationCore.ko.md 8.16.9절):
// 시스템 갱신 System State(무한 반복), 이미터 갱신 Emitter State → Spawn Rate, 입자 생성 Initialize
// Particle(수명·질량·위치 직접 값), 입자 갱신 Gravity → Solve(끌림·회전 없음) → Particle State(수명
// 끝나면 버림)를 컴파일해 PlumeSimulationHost로 dt 0.25 × 30프레임 돌린다. 기대는 모듈 기대 함수
// (SpawnRateStep·SolveStep·PsStep)를 런타임 차례(이미터 갱신 → 남은 입자 갱신 → 새 입자 생성,
// 새 입자는 그 프레임 갱신을 건너뜀, 첫 프레임은 짧은 갱신 dt)로 엮은 것이고, 남은 입자를
// Particles.UniqueID로 짝지어 수·위치·속도·나이를 bit로 비교한다.
namespace rocks::plume_cook_test {

namespace {

namespace pct = plume_compiler_test;

constexpr usize HostFrames = 30;
constexpr usize HostMaxParticles = 64;
constexpr float HostRate = 8.0f;
constexpr float HostMass = 2.0f;
// 수명 1.6 = 갱신 6번(나이 1.5)까지 산다.
constexpr float HostLifetime = 1.6f;
constexpr VmVec3 HostPosition{{40.0f, -25.0f, 60.0f}};
// 첫 프레임 짧은 갱신 dt다(PU5b2 — 새 인스턴스의 시스템 갱신).
constexpr float HostShortDelta = 0.0001f;
constexpr uint64 HostSeed = 5;
constexpr int32 HostSystemSeed = 31;
constexpr usize HostSystemStaticCount = 3;
// 자연 비활성 시험: 입자가 쌓이도록 돈 프레임 수와 남은 입자가 사라지기를 기다리는 최대 프레임
// 수다(수명 1.6 = dt 0.25로 7프레임).
constexpr usize HostWarmFrames = 10;
constexpr usize HostDrainFrames = 20;
constexpr usize HostEmitterStaticCount = 9;

constexpr StringView HostIpCall = "InitializeParticle";
constexpr StringView HostSolveCall = "SolveForcesAndVelocity";
constexpr StringView HostStateCall = "ParticleState";
constexpr StringView HostUniqueIdName = "Particles.UniqueID";
constexpr StringView HostPositionName = "Particles.Position";
constexpr StringView HostVelocityName = "Particles.Velocity";
constexpr StringView HostAgeName = "Particles.Age";

// 시험 시스템이다: 시스템 갱신이 System State(무한 반복)를 부른다.
struct HostSystem {
    explicit HostSystem(ModuleBench& bench) noexcept
        : system(bench.env, true, StringView(), {}, true), update(system.doc, system.updateMap) {
        const BenchStaticValue statics[HostSystemStaticCount] = {
            {"Loop Behavior", PlumeEmitterStateOptionsTypeName, EmitterLoopInfinite, false},
            {"Inactive Response", PlumeSystemInactiveModeTypeName, 0, false},
            {"UseLoopDelay", "bool", 0, false}};
        update.Then(BenchModuleCallStatics(system.doc, "SystemState",
                                           BenchEntry(PlumeEngineScriptSystemStateId),
                                           Span<const BenchStaticValue>(statics)));
        system.CloseUpdate(update.node, update.pin);
    }

    pct::SystemDoc system;
    BenchChain update;
};

IpCase HostIp() noexcept {
    IpCase ip;
    ip.lifetimeMode = IpLifetimeDirect;
    ip.lifetime = HostLifetime;
    ip.massMode = IpDirect;
    ip.mass = HostMass;
    ip.positionMode = IpDirect;
    ip.position = HostPosition;
    ip.determinism = false;
    return ip;
}

// 이미터다: 이미터 갱신 Emitter State(static 기본) → Spawn Rate(확률 끔), 입자 생성 Initialize
// Particle, 입자 갱신 Gravity → Solve(속도 제한·가속 제한·회전 끔, presolve 켬) → Particle
// State(수명 끝나면 버림).
void HostBuild(BenchFunctionEmitter& function) noexcept {
    BenchChain& emitterUpdate = function.emitterUpdate;
    const BenchStaticValue statics[HostEmitterStaticCount] = {
        {"Life Cycle Mode", PlumeEmitterLifeCycleModeTypeName, 0, false},
        {"Scalability Mode", PlumeEmitterScalabilityModeLimitedTypeName, 0, false},
        {"Loop Behavior", PlumeEmitterStateOptionsTypeName, 0, false},
        {"Loop Duration Mode", PlumeInfiniteLoopDurationTypeName, 0, false},
        {"Inactive Response", PlumeInactiveModeTypeName, 0, false},
        {"UseLoopDelay", "bool", 0, false},
        {"Enable Distance Culling", "bool", 0, false},
        {"Enable Visibility Culling", "bool", 0, false},
        {"Scale Spawn Count", "bool", 0, false}};
    emitterUpdate.Then(BenchModuleCallStatics(function.emitter.doc, "EmitterState",
                                              BenchEntry(PlumeEngineScriptEmitterStateId),
                                              Span<const BenchStaticValue>(statics)));
    emitterUpdate.Write("SpawnRate.SpawnRate", "float", pct::FloatBytes({HostRate}));
    emitterUpdate.Then(BenchModuleCall(function.emitter.doc, "SpawnRate",
                                       BenchEntry(PlumeEngineScriptSpawnRateId),
                                       {{"Use Spawn Probability", false}}));

    // Initialize Particle의 Ribbon 거리 binding이 읽는 이미터 속성이다.
    function.emitterSpawnName = IpDistanceName;
    function.emitterSpawnValue = IpDistanceTraveled;
    const IpCase ip = HostIp();
    IpInputs(function.spawn, HostIpCall, ip);
    function.spawn.Then(IpCall(function, HostIpCall, ip));

    BenchChain& update = function.update;
    update.Then(BenchModuleCall(function.emitter.doc, "GravityForce",
                                BenchEntry(PlumeEngineScriptGravityForceId)));
    const Guid solve = function.Call(HostSolveCall, PlumeEngineScriptSolveForcesAndVelocityId,
                                     {{"Source", "parameterMap"},
                                      {"Clamp Velocity", "bool", true},
                                      {"Limit Acceleration", "bool", true},
                                      {"Rotational Solver Is Enabled", "bool", true},
                                      {"Write to Presolve Properties", "bool", true}},
                                     {{"Dest", "parameterMap"}});
    function.SetBool(solve, "Clamp Velocity", false);
    function.SetBool(solve, "Limit Acceleration", false);
    function.SetBool(solve, "Rotational Solver Is Enabled", false);
    function.SetBool(solve, "Write to Presolve Properties", true);
    update.Then(solve);
    const Guid state = function.Call(
        HostStateCall, PlumeEngineScriptParticleStateId,
        {{"Source", "parameterMap"}, {"Kill Particles When Lifetime Has Elapsed", "bool", true}},
        {{"Dest", "parameterMap"}});
    function.SetBool(state, "Kill Particles When Lifetime Has Elapsed", true);
    update.Then(state);
}

// Solve 한 프레임 경우다: Gravity가 쓴 힘(기본 Gravity × 질량), 끌림·회전 없음.
SolveCase HostSolveCase() noexcept {
    SolveCase solve;
    solve.force = GravityForceOf(VmVec3{}, GravityDefault, HostMass);
    solve.writeDrag = false;
    solve.writeRotational = false;
    return solve;
}

// 기대 입자 하나다.
struct HostParticle {
    int32 uniqueId = 0;
    SolveParticle solve;
    PsParticle state;
};

// 기대 모델이다: 프레임마다 이미터 갱신(Spawn Rate) → 남은 입자 갱신 → 새 입자 생성.
class HostModel {
public:
    // frame의 생성 수다(이미터 갱신 — 첫 프레임은 짧은 갱신 dt).
    int32 SpawnCount(usize frame) noexcept {
        EmitterFrame values;
        values.deltaTime = frame == 0 ? HostShortDelta : BenchDeltaTime;
        SpawnRateCall call;
        call.rate = HostRate;
        return SpawnRateStep(call, values, remainder_).info.count;
    }

    void Frame(usize frame, int32 spawnCount) noexcept {
        usize kept = 0;
        for (usize index = 0; index < count_; ++index) {
            HostParticle particle = particles_[index];
            SolveStep(HostSolveCase(), particle.solve, probes_);
            PsStep(PsCase{}, frame, particle.state);
            if (particle.state.alive) {
                particles_[kept++] = particle;
            }
        }

        count_ = kept;
        for (int32 index = 0; index < spawnCount; ++index) {
            pct::Need(count_ < HostMaxParticles, "host model has too many particles");
            HostParticle& particle = particles_[count_++];
            particle = HostParticle{};
            particle.uniqueId = total_ + index;
            particle.solve.position = HostPosition;
            particle.solve.mass = HostMass;
            particle.solve.inertia = HostMass;
            particle.state.lifetime = HostLifetime;
        }

        total_ += spawnCount;
    }

    const HostParticle* Find(int32 uniqueId) const noexcept {
        for (usize index = 0; index < count_; ++index) {
            if (particles_[index].uniqueId == uniqueId) {
                return &particles_[index];
            }
        }

        return nullptr;
    }

    // Find가 돌려준 입자의 자리다(짝지은 표시에 쓴다).
    usize SlotOf(const HostParticle& particle) const noexcept {
        return static_cast<usize>(&particle - particles_);
    }

    usize Count() const noexcept {
        return count_;
    }

    int32 Total() const noexcept {
        return total_;
    }

private:
    HostParticle particles_[HostMaxParticles];
    usize count_ = 0;
    int32 total_ = 0;
    float remainder_ = 0.0f;
    FunctionProbes probes_;
};

// 입자 layout 변수 name의 첫 성분이다(kind는 float이면 floatStart, 아니면 int32Start).
PlumeDataSetVariable HostVariable(const PlumeCompiledEmitterData& emitter,
                                  StringView name) noexcept {
    auto index = emitter.particleLayout.FindVariable(name);
    pct::Need(static_cast<bool>(index), "host particle attribute is missing");
    return emitter.particleLayout.Variable(index.Value());
}

bool HostVectorIs(const ParticleBuffer& buffer, const PlumeDataSetVariable& variable, int32 row,
                  const VmVec3& expected) noexcept {
    for (uint32 axis = 0; axis < VmVector3; ++axis) {
        if (pct::FloatBits(buffer.FloatComponent(variable.floatStart + axis)[row]) !=
            pct::FloatBits(expected.v[axis])) {
            return false;
        }
    }

    return true;
}

// 런타임 입자 버퍼가 모델과 같은가(수, UniqueID로 짝지은 위치·속도·나이 bit — 다르면 stderr).
bool HostSame(const PlumeEmitterInstance& emitter, const PlumeCompiledEmitterData& compiled,
              const HostModel& model, usize frame) noexcept {
    const ParticleBuffer* buffer = emitter.Particles().CurrentData();
    const int32 rows = emitter.NumParticles();
    if (buffer == nullptr || rows != static_cast<int32>(model.Count()) ||
        emitter.Frame().totalSpawnedParticles != model.Total()) {
        fprintf(stderr, "host frame %u: %d particles (spawned %d), expected %u (spawned %d)\n",
                static_cast<uint32>(frame), rows, emitter.Frame().totalSpawnedParticles,
                static_cast<uint32>(model.Count()), model.Total());
        return false;
    }

    const PlumeDataSetVariable id = HostVariable(compiled, HostUniqueIdName);
    const PlumeDataSetVariable position = HostVariable(compiled, HostPositionName);
    const PlumeDataSetVariable velocity = HostVariable(compiled, HostVelocityName);
    const PlumeDataSetVariable age = HostVariable(compiled, HostAgeName);
    // 기대 입자는 한 번만 짝짓는다(같은 ID 두 행·빠진 입자를 수가 같아도 잡는다).
    bool matched[HostMaxParticles] = {};
    bool same = true;
    for (int32 row = 0; row < rows; ++row) {
        const int32 uniqueId = buffer->Int32Component(id.int32Start)[row];
        const HostParticle* expected = model.Find(uniqueId);
        if (expected == nullptr) {
            fprintf(stderr, "host frame %u row %d: unexpected particle %d\n",
                    static_cast<uint32>(frame), row, uniqueId);
            same = false;
            continue;
        }

        const usize slot = model.SlotOf(*expected);
        if (matched[slot]) {
            fprintf(stderr, "host frame %u row %d: particle %d appears twice\n",
                    static_cast<uint32>(frame), row, uniqueId);
            same = false;
            continue;
        }

        matched[slot] = true;

        const float actualAge = buffer->FloatComponent(age.floatStart)[row];
        if (!HostVectorIs(*buffer, position, row, expected->solve.position) ||
            !HostVectorIs(*buffer, velocity, row, expected->solve.velocity) ||
            pct::FloatBits(actualAge) != pct::FloatBits(expected->state.age)) {
            fprintf(stderr,
                    "host frame %u particle %d: position (%g, %g, %g) velocity z %g age %g, "
                    "expected (%g, %g, %g) velocity z %g age %g\n",
                    static_cast<uint32>(frame), uniqueId,
                    buffer->FloatComponent(position.floatStart)[row],
                    buffer->FloatComponent(position.floatStart + 1)[row],
                    buffer->FloatComponent(position.floatStart + 2)[row],
                    buffer->FloatComponent(velocity.floatStart + 2)[row], actualAge,
                    expected->solve.position.v[0], expected->solve.position.v[1],
                    expected->solve.position.v[2], expected->solve.velocity.v[2],
                    expected->state.age);
            same = false;
        }
    }

    return same;
}

// 완료 알림 기록이다.
struct HostNotes {
    int32 calls = 0;
    bool external = true;
};

} // namespace

// 호스트 golden: 컴파일한 시스템을 PlumeSimulationHost로 30프레임 돌려 입자 수·위치·속도·나이가
// 모듈 기대 함수 사슬과 bit로 같다. 프레임마다 이미터가 쓴 생성 요청 수도 Spawn Rate 기대와 같다.
TEST(PlumeCook_SimulationHostGolden) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    HostSystem system(bench);
    BenchFunctionEmitter function(bench);
    HostBuild(function);
    BenchCompile compiled(function.Finish(false, false), system.system, function.Emitters());
    if (!compiled.succeeded) {
        compiled.PrintMessages();
    }

    REQUIRE(compiled.succeeded);
    const PlumeCompiledSystemData& data = compiled.data;
    REQUIRE(data.emitters.Size() == 1);
    REQUIRE(data.emitters[0].spawnInfos.Size() == 1);

    PlumeSimulationHostSettings hostSettings;
    hostSettings.seed = HostSeed;
    hostSettings.limitDeltaTime = false; // BenchDeltaTime 0.25를 그대로 쓴다(clamp 없음)
    PlumeSimulationHost host(hostSettings);
    PlumeEmitterSimSettings emitters[1];
    PlumeSystemSimSettings settings;
    settings.compiled = &data;
    settings.randomSeed = HostSystemSeed;
    settings.emitters = Span<const PlumeEmitterSimSettings>(emitters);
    auto batch = host.AddSystem(settings);
    REQUIRE(static_cast<bool>(batch));
    auto instance = batch.Value()->AddInstance(PlumeInstanceSimSettings{});
    REQUIRE(static_cast<bool>(instance));

    HostModel model;
    bool same = true;
    bool requests = true;
    for (usize frame = 0; frame < HostFrames; ++frame) {
        const int32 spawnCount = model.SpawnCount(frame);
        REQUIRE(static_cast<bool>(host.Tick(BenchDeltaTime)));
        model.Frame(frame, spawnCount);
        const PlumeEmitterInstance& emitter = instance.Value()->Emitter(0);
        if (emitter.SpawnRequests()[0].count != spawnCount) {
            fprintf(stderr, "host frame %u: spawn request %d, expected %d\n",
                    static_cast<uint32>(frame), emitter.SpawnRequests()[0].count, spawnCount);
            requests = false;
        }

        same = HostSame(emitter, data.emitters[0], model, frame) && same;
    }

    CHECK(requests);
    CHECK(same);
    CHECK(model.Total() > static_cast<int32>(HostMaxParticles / 2));
    CHECK(model.Count() > 0);
    CHECK(instance.Value()->Emitter(0).ExecutionState() == PlumeExecutionState::Active);
}

// 자연 비활성(Docs/Design/Plume/08-Simulation/08.17-Pu5cInstanceStateMachine.ko.md 8.17.9절):
// Deactivate(false)는 요청 Inactive만 바꾸고, 실제 모듈 사슬이 끝낸다 — System State(Inactive
// Response Complete)가 시스템을 Inactive로, Emitter State가 이미터를 Inactive로 두어 생성을 멈추고,
// 남은 입자가 수명으로 사라지면 이미터 Complete → 인스턴스 완료(None·Complete)와 알림(external
// 거짓) 한 번이다.
TEST(PlumeCook_SimulationHostNaturalDeactivate) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    HostSystem system(bench);
    BenchFunctionEmitter function(bench);
    HostBuild(function);
    BenchCompile compiled(function.Finish(false, false), system.system, function.Emitters());
    if (!compiled.succeeded) {
        compiled.PrintMessages();
    }

    REQUIRE(compiled.succeeded);
    const PlumeCompiledSystemData& data = compiled.data;
    PlumeSimulationHostSettings hostSettings;
    hostSettings.seed = HostSeed;
    hostSettings.limitDeltaTime = false; // BenchDeltaTime 0.25를 그대로 쓴다(clamp 없음)
    PlumeSimulationHost host(hostSettings);
    PlumeEmitterSimSettings emitters[1];
    PlumeSystemSimSettings settings;
    settings.compiled = &data;
    settings.randomSeed = HostSystemSeed;
    settings.emitters = Span<const PlumeEmitterSimSettings>(emitters);
    auto batch = host.AddSystem(settings);
    REQUIRE(static_cast<bool>(batch));
    auto added = batch.Value()->AddInstance(PlumeInstanceSimSettings{});
    REQUIRE(static_cast<bool>(added));
    PlumeSystemInstance& instance = *added.Value();
    HostNotes notes;
    instance.SetCompletionHandler(PlumeCompletionHandler::CreateLambda(
        [&notes](PlumeSystemInstance&, bool external) noexcept {
            ++notes.calls;
            notes.external = external;
        }));
    for (usize frame = 0; frame < HostWarmFrames; ++frame) {
        REQUIRE(static_cast<bool>(host.Tick(BenchDeltaTime)));
    }

    const PlumeEmitterInstance& emitter = instance.Emitter(0);
    REQUIRE(emitter.NumParticles() > 0);
    CHECK(instance.ActualExecutionState() == PlumeExecutionState::Active);
    const int32 spawned = emitter.Frame().totalSpawnedParticles;
    instance.Deactivate(false);
    REQUIRE(static_cast<bool>(host.Tick(BenchDeltaTime)));
    CHECK(instance.Frame().ownerExecutionState == PlumeExecutionState::Inactive);
    CHECK(instance.ActualExecutionState() == PlumeExecutionState::Inactive);
    CHECK(emitter.ExecutionState() == PlumeExecutionState::Inactive);
    // Spawn Rate는 생성 요청을 계속 쓰지만 Inactive 이미터는 만들지 않는다(UE도 Active일 때만
    // 생성).
    CHECK(emitter.Frame().totalSpawnedParticles == spawned);
    CHECK(instance.State() == PlumeSystemInstanceState::Running);
    int32 previous = emitter.NumParticles();
    REQUIRE(previous > 0);
    bool shrinking = true;
    usize frames = 0;
    while (instance.State() == PlumeSystemInstanceState::Running && frames < HostDrainFrames) {
        REQUIRE(static_cast<bool>(host.Tick(BenchDeltaTime)));
        ++frames;
        if (instance.State() == PlumeSystemInstanceState::Running) {
            shrinking = emitter.NumParticles() <= previous &&
                        emitter.Frame().totalSpawnedParticles == spawned && shrinking;
            previous = emitter.NumParticles();
        }
    }

    CHECK(shrinking);
    CHECK(instance.State() == PlumeSystemInstanceState::None);
    CHECK(instance.ActualExecutionState() == PlumeExecutionState::Complete);
    CHECK(instance.RequestedExecutionState() == PlumeExecutionState::Complete);
    CHECK(instance.Emitter(0).ExecutionState() == PlumeExecutionState::Complete);
    CHECK(instance.Emitter(0).NumParticles() == 0);
    CHECK(notes.calls == 1);
    CHECK(!notes.external);
    REQUIRE(static_cast<bool>(host.Tick(BenchDeltaTime)));
    CHECK(notes.calls == 1);
}

// 기본 모듈 시스템(Spawn Rate + Initialize Particle + Gravity·Solve·Particle State)의 보간 생성
// 컴파일(08.18.6절 PU5d1): 컴파일이 메시지 없이 성공하고(System.CurrentLoopDelay 읽기는 처음 값 0 —
// PUD553) 입자 생성 역할은 ParticleSpawnInterpolated다. 모듈
// 입력(LiveConstant)은 이전 값 짝이 없다(근원 종류 — 8.18.1절). 같은 설정으로 돌리면 이미터가
// Active로 입자를 만든다.
TEST(PlumeCook_SimulationHostInterpolatedModules) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    HostSystem system(bench);
    BenchFunctionEmitter function(bench);
    HostBuild(function);
    function.Finish(false, false);
    function.entries[0].interpolatedSpawn = PlumeInterpolatedSpawnMode::Interpolation;
    BenchCompile compiled(bench, system.system, function.Emitters());
    if (!compiled.succeeded || !compiled.messages.IsEmpty()) {
        compiled.PrintMessages();
    }

    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    const PlumeCompiledSystemData& data = compiled.data;
    REQUIRE(data.emitters.Size() == 1);
    const PlumeCompiledScriptData& spawn = data.emitters[0].particleSpawn;
    CHECK(spawn.role == PlumeScriptRole::ParticleSpawnInterpolated);
    usize live = 0;
    for (const PlumeCompiledUniformData& uniform : spawn.uniforms) {
        if (uniform.source.kind != PlumeUniformSourceKind::LiveConstant) {
            continue;
        }

        ++live;
        CHECK(!uniform.source.previous);
        for (const PlumeCompiledUniformData& other : spawn.uniforms) {
            CHECK(!(other.source.previous && other.source.kind == uniform.source.kind &&
                    other.source.index == uniform.source.index));
        }
    }

    CHECK(live > 0);
    PlumeSimulationHostSettings hostSettings;
    hostSettings.seed = HostSeed;
    hostSettings.limitDeltaTime = false; // BenchDeltaTime 0.25를 그대로 쓴다(clamp 없음)
    PlumeSimulationHost host(hostSettings);
    PlumeEmitterSimSettings emitters[1];
    emitters[0].interpolatedSpawn = PlumeInterpolatedSpawnMode::Interpolation;
    PlumeSystemSimSettings settings;
    settings.compiled = &data;
    settings.randomSeed = HostSystemSeed;
    settings.emitters = Span<const PlumeEmitterSimSettings>(emitters);
    auto batch = host.AddSystem(settings);
    REQUIRE(static_cast<bool>(batch));
    auto instance = batch.Value()->AddInstance(PlumeInstanceSimSettings{});
    REQUIRE(static_cast<bool>(instance));
    for (usize frame = 0; frame < HostWarmFrames; ++frame) {
        REQUIRE(static_cast<bool>(host.Tick(BenchDeltaTime)));
    }

    CHECK(instance.Value()->Emitter(0).ExecutionState() == PlumeExecutionState::Active);
    CHECK(instance.Value()->Emitter(0).NumParticles() > 0);
}

} // namespace rocks::plume_cook_test
