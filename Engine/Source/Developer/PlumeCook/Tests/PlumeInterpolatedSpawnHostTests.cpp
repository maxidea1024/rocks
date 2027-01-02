#include "PlumeEmitterExpected.h"
#include "PlumeEmitterStateExpected.h"

#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>

#include <Base/InitializerList.h>
#include <Core/Math/Transform.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/ParticleSet.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeLibraryEnums.h>
#include <Plume/PlumeLimits.h>
#include <Plume/PlumeResetMode.h>
#include <Plume/PlumeSimTarget.h>
#include <Plume/PlumeSimulationHost.h>
#include <Plume/PlumeSystemInstance.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// PU5d2 보간 생성 호스트 시험이다(Docs/Design/Plume/08-Simulation/08.18-Pu5dSpawnDetails.ko.md
// 8.18.4절, 시험 목록 8.18.6절): 이미터 갱신 Emitter State → Spawn Rate(SpawnGroup 3), 입자 생성은
// Engine.Owner.Position → Particles.Position·User.Speed → Particles.Speed, 입자 갱신은
// Engine.DeltaTime → Particles.Mass·Emitter.SpawnGroup → Particles.Group·Engine.ExecutionCount →
// Particles.Count다. tick 전 SetTransform으로 소유자를 움직이며 PlumeSimulationHost로 돌리고,
// 기대는 Spawn Rate 기대 함수(SpawnRateStep)의 생성 정보로 행마다 생성 시각을 구해 위치·User 값을
// 이전 → 지금 lerp(VM 차례)로, 갱신 부분은 남은 시간(dt − 생성 시각)과 생성 실행 값(spawn
// group·생성 수)으로 만든 것이다. 입자는 죽지 않고 Particles.UniqueID로 짝지어 bit로 비교한다.
// PU5d3(8.18.5절) 생성 세부 — 생성 정보 셋의 UniqueID 누계·spawn group·영속 ID 재사용·acquire
// tag·죽음 압축 — 도 같은 틀(실제 모듈 Spawn Burst·Spawn Rate 컴파일 + 호스트)로 본다.
namespace rocks::plume_cook_test {

namespace {

namespace pct = plume_compiler_test;

constexpr usize IhFrames = 12;
constexpr usize IhMaxParticles = 64;
constexpr float IhRate = 8.0f;
constexpr int32 IhGroup = 3;
// 첫 프레임 짧은 갱신 dt다(PU5b2 — 새 인스턴스의 시스템 갱신).
constexpr float IhShortDelta = 0.0001f;
constexpr uint64 IhSeed = 9;
constexpr int32 IhSystemSeed = 17;
constexpr usize IhSystemStaticCount = 3;
constexpr usize IhEmitterStaticCount = 9;
constexpr float IhSpeedBefore = 2.0f;
constexpr float IhSpeedAfter = 5.0f;
// User.Speed를 바꾸는 프레임이다(그 프레임 생성은 이전 → 지금 값 사이다).
constexpr usize IhSpeedFrame = 6;
// 일시정지 시험: 멈추기 전 프레임 수다.
constexpr usize IhPauseFrame = 4;
// 재설정 시험: 재설정 전 프레임 수와 재설정 뒤 프레임 수다.
constexpr usize IhResetFrame = 5;
constexpr usize IhAfterResetFrames = 4;
// 프레임 k의 소유자 위치는 (IhBaseX + IhStepX × k, IhStepY × k, IhStepZ × k)다(float로 정확한 값).
constexpr double IhBaseX = 8.0;
constexpr double IhStepX = 16.0;
constexpr double IhStepY = -3.0;
constexpr double IhStepZ = 0.5;
// 멈춘 동안·재설정 때 둔 위치다(이 값이 이전 값이 되면 안 되는 곳·되어야 하는 곳).
constexpr double IhPausedX = -500.0;
constexpr double IhResetX = 300.0;
constexpr double IhResetZ = -40.0;
// rebase 시험(08.19-Pu5eSpaceAndBounds.ko.md 8.19.3절): 이 프레임부터 소유자가 tile 2(문턱 2
// tile)로 건너가 Rebase한다.
constexpr usize IhRebaseFrame = 4;
constexpr double IhRebaseTiles = 2.0;

constexpr StringView IhSpeedName = "User.Speed";
constexpr StringView IhUniqueIdName = "Particles.UniqueID";
constexpr StringView IhPositionName = "Particles.Position";
constexpr StringView IhSpeedAttribute = "Particles.Speed";
constexpr StringView IhMassName = "Particles.Mass";
constexpr StringView IhGroupName = "Particles.Group";
constexpr StringView IhCountName = "Particles.Count";
// PU5d3 생성 세부(8.18.5절): 생성 정보 셋(Spawn Burst 호출 셋 — 이름·수·그룹), 생성이 죽이는
// 행, 갱신이 죽이는 Tag, 영속 ID 시험의 burst·rate·프레임 수·ID 표 상한이다.
struct SdBurst {
    StringView call;
    StringView countName;
    StringView groupName;
    int32 count;
    int32 group;
};

constexpr usize SdBurstCount = 3;
constexpr SdBurst SdBursts[SdBurstCount] = {
    {"BurstA", "BurstA.Spawn Count", "BurstA.Spawn Group", 2, 1},
    {"BurstB", "BurstB.Spawn Count", "BurstB.Spawn Group", 3, 2},
    {"BurstC", "BurstC.Spawn Count", "BurstC.Spawn Group", 4, 5}};
constexpr SdBurst SdIdBurst = {"BurstId", "BurstId.Spawn Count", "BurstId.Spawn Group", 4, 0};
// 보간 생성 golden의 첫 프레임 burst다(Spawn Time 0 — 첫 프레임 생성이 이전 값 = 지금 값을 읽는다).
constexpr SdBurst IhBurst = {"BurstIh", "BurstIh.Spawn Count", "BurstIh.Spawn Group", 3, 4};
constexpr int32 SdSpawnKilledRow = 1;
constexpr int32 SdUpdateKilledTag = 2;
constexpr float SdIdRate = 16.0f;
constexpr usize SdIdFrames = 10;
constexpr usize SdMaxIds = 256;
constexpr StringView SdTagName = "Particles.Tag";
constexpr StringView SdUpdateGroupName = "Particles.UpdateGroup";
constexpr StringView SdIdName = "Particles.ID";

constexpr const char* IhGpuMismatchTemplate =
    "Emitter {Name} simulation target does not match its compiled GPU kernel; the emitter is "
    "disabled";
constexpr const char* IhGpuNotSupportedTemplate =
    "Emitter {Name} uses GPU simulation, which is not supported yet; the emitter is disabled";
constexpr const char* IhMismatchTemplate =
    "Emitter {Name} interpolated spawn setting does not match its compiled spawn script; it is "
    "disabled";

// 시험 시스템이다: 시스템 갱신이 System State(무한 반복)를 부르고 User.Speed를 선언한다.
struct IhSystem {
    explicit IhSystem(ModuleBench& bench) noexcept
        : system(bench.env, true, StringView(), {}, true), update(system.doc, system.updateMap) {
        users[0] = {bench.env.Intern(IhSpeedName), PlumeTypes::Float};
        system.userParameters = Span<const PlumeUserParameterDecl>(users);
        const BenchStaticValue statics[IhSystemStaticCount] = {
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
    PlumeUserParameterDecl users[1];
};

// 이미터 갱신 첫 호출 Emitter State(static 기본 — 무한 반복)다.
void IhEmitterState(BenchFunctionEmitter& function) noexcept {
    const BenchStaticValue statics[IhEmitterStaticCount] = {
        {"Life Cycle Mode", PlumeEmitterLifeCycleModeTypeName, 0, false},
        {"Scalability Mode", PlumeEmitterScalabilityModeLimitedTypeName, 0, false},
        {"Loop Behavior", PlumeEmitterStateOptionsTypeName, 0, false},
        {"Loop Duration Mode", PlumeInfiniteLoopDurationTypeName, 0, false},
        {"Inactive Response", PlumeInactiveModeTypeName, 0, false},
        {"UseLoopDelay", "bool", 0, false},
        {"Enable Distance Culling", "bool", 0, false},
        {"Enable Visibility Culling", "bool", 0, false},
        {"Scale Spawn Count", "bool", 0, false}};
    function.emitterUpdate.Then(BenchModuleCallStatics(function.emitter.doc, "EmitterState",
                                                       BenchEntry(PlumeEngineScriptEmitterStateId),
                                                       Span<const BenchStaticValue>(statics)));
}

// Spawn Rate 호출(확률 끔)이다.
void IhSpawnRate(BenchFunctionEmitter& function, float rate, int32 group) noexcept {
    BenchChain& emitterUpdate = function.emitterUpdate;
    emitterUpdate.Write("SpawnRate.SpawnRate", "float", pct::FloatBytes({rate}));
    emitterUpdate.Write("SpawnRate.SpawnGroup", "int", pct::IntBytes({group}));
    emitterUpdate.Then(BenchModuleCall(function.emitter.doc, "SpawnRate",
                                       BenchEntry(PlumeEngineScriptSpawnRateId),
                                       {{"Use Spawn Probability", false}}));
}

// Spawn Burst Instantaneous 호출(Spawn Time 0 — 첫 프레임, 확률·반복 한도 끔)이다.
void SdBurstCall(BenchFunctionEmitter& function, const SdBurst& burst) noexcept {
    BenchChain& emitterUpdate = function.emitterUpdate;
    emitterUpdate.Write(burst.countName, "int", pct::IntBytes({burst.count}));
    emitterUpdate.Write(burst.groupName, "int", pct::IntBytes({burst.group}));
    emitterUpdate.Then(BenchModuleCall(
        function.emitter.doc, burst.call, BenchEntry(PlumeEngineScriptSpawnBurst_InstantaneousId),
        {{"Use Spawn Probability", false}, {"UseLoopCountLimit", false}}));
}

// 입자 생성: Particles.Tag = ExecIndex, DataInstance.Alive = ExecIndex != SdSpawnKilledRow.
void SdSpawnTagAndKill(BenchFunctionEmitter& function) noexcept {
    pct::ScriptDoc& doc = function.emitter.doc;
    const Guid index = doc.MapGet({{"Engine.ExecIndex", "int"}});
    doc.Connect(function.spawn.node, function.spawn.pin, index, "Source");
    const Guid compare = function.Op("Numeric::CmpNEQ", {{"A", "int"}, {"B", "int"}});
    function.SetInt(compare, "B", SdSpawnKilledRow);
    doc.Connect(index, "Engine.ExecIndex", compare, "A");
    const Guid set = doc.MapSet({{SdTagName, "int"}, {"DataInstance.Alive", "bool"}});
    doc.Connect(index, "Engine.ExecIndex", set, SdTagName);
    doc.Connect(compare, "Result", set, "DataInstance.Alive");
    function.spawn.Then(set);
}

// 입자 갱신: DataInstance.Alive = Alive ∧ Tag != SdUpdateKilledTag(보간 갱신 부분에서는 생성
// 마스크를 지킨다).
void SdUpdateKill(BenchFunctionEmitter& function) noexcept {
    pct::ScriptDoc& doc = function.emitter.doc;
    const Guid read = doc.MapGet({{SdTagName, "int"}, {"DataInstance.Alive", "bool"}});
    doc.Connect(function.update.node, function.update.pin, read, "Source");
    const Guid compare = function.Op("Numeric::CmpNEQ", {{"A", "int"}, {"B", "int"}});
    function.SetInt(compare, "B", SdUpdateKilledTag);
    doc.Connect(read, SdTagName, compare, "A");
    const Guid both = function.Op("Boolean::LogicAnd", {});
    doc.Connect(read, "DataInstance.Alive", both, "A");
    doc.Connect(compare, "Result", both, "B");
    function.update.Store(both, "Result", "DataInstance.Alive", "bool");
}

// 생성 index·spawn group 이미터: burst 셋, 생성은 Tag·죽임·Particles.Group = Emitter.SpawnGroup,
// 갱신은 Particles.UpdateGroup = Emitter.SpawnGroup이다.
void SdGroupBuild(BenchFunctionEmitter& function) noexcept {
    IhEmitterState(function);
    for (const SdBurst& burst : SdBursts) {
        SdBurstCall(function, burst);
    }

    SdSpawnTagAndKill(function);
    function.spawn.Copy("Emitter.SpawnGroup", IhGroupName, "int");
    function.update.Copy("Emitter.SpawnGroup", SdUpdateGroupName, "int");
}

// 영속 ID 이미터: 첫 프레임 burst 4 + Spawn Rate 16(dt 0.25면 프레임마다 4), 생성은 행 1을, 갱신은
// Tag 2를 죽인다.
void SdIdBuild(BenchFunctionEmitter& function) noexcept {
    IhEmitterState(function);
    SdBurstCall(function, SdIdBurst);
    IhSpawnRate(function, SdIdRate, 0);
    SdSpawnTagAndKill(function);
    SdUpdateKill(function);
}

// 이미터 사슬이다(파일 머리 설명 — Spawn Rate 뒤 첫 프레임 burst).
void IhBuild(BenchFunctionEmitter& function) noexcept {
    IhEmitterState(function);
    IhSpawnRate(function, IhRate, IhGroup);
    SdBurstCall(function, IhBurst);

    function.spawn.Copy("Engine.Owner.Position", IhPositionName, "position");
    function.spawn.Copy(IhSpeedName, IhSpeedAttribute, "float");
    function.update.Copy("Engine.DeltaTime", IhMassName, "float");
    function.update.Copy("Emitter.SpawnGroup", IhGroupName, "int");
    function.update.Copy("Engine.ExecutionCount", IhCountName, "int");
}

// 이미터 사슬을 짓는 함수다.
using IhBuilder = void (*)(BenchFunctionEmitter& function);

// 시스템을 mode로 컴파일한다(BenchCompile은 형식 쓰기·읽기까지 한다).
struct IhCompile {
    IhCompile(ModuleBench& bench, PlumeInterpolatedSpawnMode mode, IhBuilder build = IhBuild,
              bool persistentIds = false) noexcept
        : system(bench), function(bench), compiled(Compile(bench, mode, build, persistentIds)) {
    }

    BenchCompile Compile(ModuleBench& bench, PlumeInterpolatedSpawnMode mode, IhBuilder build,
                         bool persistentIds) noexcept {
        build(function);
        function.Finish(false, false);
        function.entries[0].interpolatedSpawn = mode;
        function.entries[0].persistentIds = persistentIds;
        return BenchCompile(bench, system.system, function.Emitters());
    }

    // 컴파일이 성공하고 메시지가 없는가(아니면 메시지를 찍는다). 지연 없는 System State와 Emitter
    // State 조합의 System.CurrentLoopDelay 읽기는 처음 값 0이라 경고가 없다(06.12.11 uniform 근원
    // 4a, PUD553).
    bool Clean() const noexcept {
        if (!compiled.succeeded || !compiled.messages.IsEmpty()) {
            compiled.PrintMessages();
        }

        return compiled.succeeded && compiled.messages.IsEmpty();
    }

    IhSystem system;
    BenchFunctionEmitter function;
    BenchCompile compiled;
};

// 호스트·묶음·인스턴스 하나다(User.Speed 기본 IhSpeedBefore).
struct IhRun {
    IhRun(const PlumeCompiledSystemData& data, PlumeInterpolatedSpawnMode setting,
          PlumeSimTarget target = PlumeSimTarget::Cpu) noexcept
        : host(HostSettings()) {
        emitters[0].interpolatedSpawn = setting;
        emitters[0].simTarget = target;
        users[0] = {
            IhSpeedName, PlumeTypes::Float,
            Span<const uint8>(reinterpret_cast<const uint8*>(&defaultSpeed), sizeof(defaultSpeed))};
        PlumeSystemSimSettings settings;
        settings.compiled = &data;
        settings.randomSeed = IhSystemSeed;
        settings.userParameters = Span<const PlumeSimUserParameter>(users);
        settings.emitters = Span<const PlumeEmitterSimSettings>(emitters);
        auto batch = host.AddSystem(settings);
        pct::Need(static_cast<bool>(batch), "interpolated host system was not added");
        auto added = batch.Value()->AddInstance(PlumeInstanceSimSettings{});
        pct::Need(static_cast<bool>(added), "interpolated host instance was not added");
        instance = added.Value();
    }

    static PlumeSimulationHostSettings HostSettings() noexcept {
        PlumeSimulationHostSettings settings;
        settings.seed = IhSeed;
        settings.limitDeltaTime = false; // BenchDeltaTime 0.25를 그대로 쓴다(clamp 없음)
        return settings;
    }

    float defaultSpeed = IhSpeedBefore;
    PlumeSimUserParameter users[1];
    PlumeEmitterSimSettings emitters[1];
    PlumeSimulationHost host;
    PlumeSystemInstance* instance = nullptr;
};

// 프레임 frame의 소유자 위치다.
Vec3d IhPosition(usize frame) noexcept {
    const double step = static_cast<double>(frame);
    return Vec3d(IhBaseX + IhStepX * step, IhStepY * step, IhStepZ * step);
}

Transform IhTransform(const Vec3d& position) noexcept {
    Transform transform;
    transform.translation = position;
    return transform;
}

// VM lerp(a, b, t) = b × t + a × (1 − t)다(곱과 더하기는 따로 — 합치지 않는다).
float IhLerp(float before, float now, float t) noexcept {
    const float rest = 1.0f - t;
    const float right = now * t;
    const float left = before * rest;
    return right + left;
}

// 기대 입자 하나다.
struct IhParticle {
    int32 uniqueId = 0;
    float position[3] = {};
    float speed = 0.0f;
    float mass = 0.0f;
    int32 group = 0;
    int32 count = 0;
};

// 기대 모델이다: 프레임마다 이미터 갱신(Spawn Rate, 첫 프레임은 burst도) → 남은 입자 갱신 → 새
// 입자 생성(link — 생성 부분 보간 + 갱신 부분).
class IhModel {
public:
    explicit IhModel(PlumeInterpolatedSpawnMode mode) noexcept : mode_(mode) {
    }

    // 한 프레임이다: infoDt는 이미터 갱신(생성 정보) dt — 첫 프레임은 짧은 dt —, dt는 입자 스크립트
    // Engine.DeltaTime, position·speed는 tick 전 지금 값이다.
    void Frame(float infoDt, float dt, const Vec3d& position, float speed) noexcept {
        EmitterFrame values;
        values.deltaTime = infoDt;
        SpawnRateCall rate;
        rate.rate = IhRate;
        rate.group = IhGroup;
        EmitterSpawnInfo infos[2] = {SpawnRateStep(rate, values, remainder_).info, {}};
        if (first_) {
            // 결합 재설정 뒤 첫 tick은 이전 값 = 지금 값이다(UE ParametersValid — 08.18.4절).
            SetPrevious(position);
            previousSpeed_ = speed;
            // 첫 이미터 갱신 뒤 LoopedAge = infoDt라 Spawn Time 0 burst가 이 프레임에 든다.
            values.loopedAge = infoDt;
            SpawnBurstCall burst;
            burst.count = IhBurst.count;
            burst.group = IhBurst.group;
            infos[1] = SpawnBurstStep(burst, values).info;
            first_ = false;
        }

        for (usize index = 0; index < count_; ++index) {
            IhParticle& particle = particles_[index];
            particle.mass = dt;
            particle.group = 0;
            particle.count = static_cast<int32>(count_);
        }

        const float now[3] = {static_cast<float>(position.x), static_cast<float>(position.y),
                              static_cast<float>(position.z)};
        const float inverse = 1.0f / dt;
        for (const EmitterSpawnInfo& info : infos) {
            for (int32 row = 0; row < info.count; ++row) {
                pct::Need(count_ < IhMaxParticles,
                          "interpolated host model has too many particles");
                const float spawnTime = SpawnTime(info, dt, row);
                const float interp = spawnTime * inverse;
                IhParticle& particle = particles_[count_++];
                particle = IhParticle{};
                particle.uniqueId = total_ + row;
                for (usize axis = 0; axis < 3; ++axis) {
                    particle.position[axis] = IhLerp(previousPosition_[axis], now[axis], interp);
                }

                particle.speed = IhLerp(previousSpeed_, speed, interp);
                particle.mass = dt - spawnTime;
                particle.group = info.group;
                particle.count = info.count;
            }

            total_ += info.count;
        }

        SetPrevious(position);
        previousSpeed_ = speed;
    }

    // tile rebase다(8.19.2절 옮기기 루틴): 남은 입자 위치와 이전 위치에 float 이동량을 더한다.
    void Rebase(const Vec3& shift) noexcept {
        const float components[3] = {shift.x, shift.y, shift.z};
        for (usize index = 0; index < count_; ++index) {
            for (usize axis = 0; axis < 3; ++axis) {
                particles_[index].position[axis] += components[axis];
            }
        }

        for (usize axis = 0; axis < 3; ++axis) {
            previousPosition_[axis] += components[axis];
        }
    }

    // 첫 프레임 burst로 생긴 입자 수다.
    static int32 BurstCount() noexcept {
        return IhBurst.count;
    }

    const IhParticle* Find(int32 uniqueId) const noexcept {
        for (usize index = 0; index < count_; ++index) {
            if (particles_[index].uniqueId == uniqueId) {
                return &particles_[index];
            }
        }

        return nullptr;
    }

    usize Count() const noexcept {
        return count_;
    }

    int32 Total() const noexcept {
        return total_;
    }

private:
    // 행 row의 생성 시각이다(8.18.1절 — Interpolation은 StartDt + Interval × row, RunUpdateScript는
    // dt − StartDt).
    float SpawnTime(const EmitterSpawnInfo& info, float dt, int32 row) const noexcept {
        if (mode_ == PlumeInterpolatedSpawnMode::RunUpdateScript) {
            return dt - info.interpStartDt;
        }

        const float offset = info.intervalDt * static_cast<float>(row);
        return info.interpStartDt + offset;
    }

    void SetPrevious(const Vec3d& position) noexcept {
        previousPosition_[0] = static_cast<float>(position.x);
        previousPosition_[1] = static_cast<float>(position.y);
        previousPosition_[2] = static_cast<float>(position.z);
    }

    PlumeInterpolatedSpawnMode mode_;
    IhParticle particles_[IhMaxParticles];
    usize count_ = 0;
    int32 total_ = 0;
    float remainder_ = 0.0f;
    float previousPosition_[3] = {};
    float previousSpeed_ = 0.0f;
    bool first_ = true;
};

PlumeDataSetVariable IhVariable(const PlumeCompiledEmitterData& emitter, StringView name) noexcept {
    auto index = emitter.particleLayout.FindVariable(name);
    pct::Need(static_cast<bool>(index), "interpolated host particle attribute is missing");
    return emitter.particleLayout.Variable(index.Value());
}

// 런타임 입자 버퍼가 모델과 같은가(수·생성 합계, UniqueID로 짝지은 값 bit — 다르면 stderr).
bool IhSame(const PlumeEmitterInstance& emitter, const PlumeCompiledEmitterData& compiled,
            const IhModel& model, usize frame) noexcept {
    const ParticleBuffer* buffer = emitter.Particles().CurrentData();
    const int32 rows = emitter.NumParticles();
    if (buffer == nullptr || rows != static_cast<int32>(model.Count()) ||
        emitter.Frame().totalSpawnedParticles != model.Total()) {
        fprintf(stderr, "interp host frame %u: %d particles (spawned %d), expected %u (%d)\n",
                static_cast<uint32>(frame), rows, emitter.Frame().totalSpawnedParticles,
                static_cast<uint32>(model.Count()), model.Total());
        return false;
    }

    const PlumeDataSetVariable id = IhVariable(compiled, IhUniqueIdName);
    const PlumeDataSetVariable position = IhVariable(compiled, IhPositionName);
    const PlumeDataSetVariable speed = IhVariable(compiled, IhSpeedAttribute);
    const PlumeDataSetVariable mass = IhVariable(compiled, IhMassName);
    const PlumeDataSetVariable group = IhVariable(compiled, IhGroupName);
    const PlumeDataSetVariable count = IhVariable(compiled, IhCountName);
    bool same = true;
    for (int32 row = 0; row < rows; ++row) {
        const int32 uniqueId = buffer->Int32Component(id.int32Start)[row];
        const IhParticle* expected = model.Find(uniqueId);
        if (expected == nullptr) {
            fprintf(stderr, "interp host frame %u row %d: unexpected particle %d\n",
                    static_cast<uint32>(frame), row, uniqueId);
            same = false;
            continue;
        }

        bool match = true;
        float actual[3] = {};
        for (uint32 axis = 0; axis < 3; ++axis) {
            actual[axis] = buffer->FloatComponent(position.floatStart + axis)[row];
            match =
                pct::FloatBits(actual[axis]) == pct::FloatBits(expected->position[axis]) && match;
        }

        const float actualSpeed = buffer->FloatComponent(speed.floatStart)[row];
        const float actualMass = buffer->FloatComponent(mass.floatStart)[row];
        const int32 actualGroup = buffer->Int32Component(group.int32Start)[row];
        const int32 actualCount = buffer->Int32Component(count.int32Start)[row];
        match = match && pct::FloatBits(actualSpeed) == pct::FloatBits(expected->speed) &&
                pct::FloatBits(actualMass) == pct::FloatBits(expected->mass) &&
                actualGroup == expected->group && actualCount == expected->count;
        if (!match) {
            fprintf(stderr,
                    "interp host frame %u particle %d: position (%g, %g, %g) speed %g mass %g "
                    "group %d count %d, expected (%g, %g, %g) speed %g mass %g group %d "
                    "count %d\n",
                    static_cast<uint32>(frame), uniqueId, actual[0], actual[1], actual[2],
                    actualSpeed, actualMass, actualGroup, actualCount, expected->position[0],
                    expected->position[1], expected->position[2], expected->speed, expected->mass,
                    expected->group, expected->count);
            same = false;
        }
    }

    return same;
}

// 프레임 하나를 둘 다에 돈다: tick 전 위치·User.Speed를 두고 호스트 tick, 모델 한 프레임, 비교다.
bool IhStep(IhRun& run, IhModel& model, const PlumeCompiledEmitterData& compiled, usize frame,
            const Vec3d& position, float speed, bool first) noexcept {
    pct::Need(static_cast<bool>(run.instance->SetTransform(IhTransform(position))),
              "interpolated host transform failed");
    pct::Need(static_cast<bool>(run.instance->Users().SetFloat(IhSpeedName, speed)),
              "interpolated host user value failed");
    pct::Need(static_cast<bool>(run.host.Tick(BenchDeltaTime)), "interpolated host tick failed");
    model.Frame(first ? IhShortDelta : BenchDeltaTime, BenchDeltaTime, position, speed);
    return IhSame(run.instance->Emitter(0), compiled, model, frame);
}

float IhSpeedAt(usize frame) noexcept {
    return frame < IhSpeedFrame ? IhSpeedBefore : IhSpeedAfter;
}

// 움직이는 소유자 golden이다(mode 컴파일·같은 설정).
void IhGolden(PlumeInterpolatedSpawnMode mode) noexcept {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    IhCompile compile(bench, mode);
    REQUIRE(compile.Clean());
    const PlumeCompiledSystemData& data = compile.compiled.data;
    REQUIRE(data.emitters.Size() == 1);
    CHECK(data.emitters[0].particleSpawn.role == PlumeScriptRole::ParticleSpawnInterpolated);
    IhRun run(data, mode);
    // 첫 tick 전 이전 값은 지금 값이다(활성화가 결합을 재설정 — UE ParametersValid).
    CHECK(run.instance->PreviousFrame().ownerPosition == run.instance->Frame().ownerPosition);
    IhModel model(mode);
    bool same = true;
    for (usize frame = 0; frame < IhFrames; ++frame) {
        same = IhStep(run, model, data.emitters[0], frame, IhPosition(frame), IhSpeedAt(frame),
                      frame == 0) &&
               same;
        if (frame == 0) {
            // 첫 프레임은 burst만 생성한다(Spawn Rate는 짧은 dt라 0개).
            CHECK(model.Total() == IhModel::BurstCount());
        }
    }

    CHECK(same);
    CHECK(model.Total() > static_cast<int32>(IhFrames));
    CHECK(run.instance->Emitter(0).ExecutionState() == PlumeExecutionState::Active);
}

} // namespace

// 호스트 golden(Interpolation): 행 r의 생성 시각 = InterpStartDt + IntervalDt × r, 위치·User 값은
// 이전 → 지금 lerp, 생성 프레임의 갱신 부분은 dt − 생성 시각·spawn group·생성 수를 읽는다. 다음
// 프레임부터는 독립 갱신(dt·0·지난 입자 수)이다. User.Speed를 바꾼 프레임은 이전 → 새 값 사이다.
TEST(PlumeCook_InterpolatedSpawnHostGolden) {
    IhGolden(PlumeInterpolatedSpawnMode::Interpolation);
}

// 호스트 golden(RunUpdateScript): 모든 행의 생성 시각 = dt − InterpStartDt다.
TEST(PlumeCook_InterpolatedSpawnHostRunUpdateScript) {
    IhGolden(PlumeInterpolatedSpawnMode::RunUpdateScript);
}

// 일시정지한 동안은 이전 값을 옮기지 않는다: 멈춘 tick 뒤 풀면 생성은 멈추기 전 마지막 프레임
// 위치에서 지금 위치로 보간한다(멈춘 동안 둔 위치는 쓰지 않는다).
TEST(PlumeCook_InterpolatedSpawnHostPause) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    const PlumeInterpolatedSpawnMode mode = PlumeInterpolatedSpawnMode::Interpolation;
    IhCompile compile(bench, mode);
    REQUIRE(compile.Clean());
    const PlumeCompiledSystemData& data = compile.compiled.data;
    IhRun run(data, mode);
    IhModel model(mode);
    bool same = true;
    for (usize frame = 0; frame < IhPauseFrame; ++frame) {
        same = IhStep(run, model, data.emitters[0], frame, IhPosition(frame), IhSpeedBefore,
                      frame == 0) &&
               same;
    }

    REQUIRE(static_cast<bool>(run.instance->SetPaused(true)));
    REQUIRE(static_cast<bool>(run.instance->SetTransform(IhTransform(Vec3d(IhPausedX, 0.0, 0.0)))));
    REQUIRE(static_cast<bool>(run.host.Tick(BenchDeltaTime)));
    CHECK(run.instance->PreviousFrame().ownerPosition ==
          Vec3(static_cast<float>(IhPosition(IhPauseFrame - 1).x),
               static_cast<float>(IhPosition(IhPauseFrame - 1).y),
               static_cast<float>(IhPosition(IhPauseFrame - 1).z)));
    REQUIRE(static_cast<bool>(run.instance->SetPaused(false)));
    for (usize frame = IhPauseFrame; frame < IhFrames; ++frame) {
        same =
            IhStep(run, model, data.emitters[0], frame, IhPosition(frame), IhSpeedBefore, false) &&
            same;
    }

    CHECK(same);
}

// 재설정(PUD143 — UE ParametersValid): ResetSystem(달리는 인스턴스)은 결합을 두므로 이전 값이
// 마지막 tick 값 그대로고, ResetAll은 결합을 재설정해 첫 tick의 이전 값이 그 tick의 지금 값이다
// (SetTransform은 다음 모으기에 들어가므로 tick 전 Frame()은 마지막 tick 값 — 8.19.2절).
// 재설정 뒤 첫 프레임은 새 인스턴스처럼 짧은 dt와 burst이고, burst 입자는 재설정 뒤 위치·새
// User.Speed를 그대로 읽는다(재설정 전 값이 섞이지 않는다). 그 뒤 생성은 다시 움직이는 소유자에서
// 보간한다.
TEST(PlumeCook_InterpolatedSpawnHostReset) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    const PlumeInterpolatedSpawnMode mode = PlumeInterpolatedSpawnMode::Interpolation;
    IhCompile compile(bench, mode);
    REQUIRE(compile.Clean());
    const PlumeCompiledSystemData& data = compile.compiled.data;
    IhRun run(data, mode);
    IhModel model(mode);
    bool same = true;
    for (usize frame = 0; frame < IhResetFrame; ++frame) {
        same = IhStep(run, model, data.emitters[0], frame, IhPosition(frame), IhSpeedBefore,
                      frame == 0) &&
               same;
    }

    const Vec3d reset(IhResetX, 0.0, IhResetZ);
    const Vec3d last = IhPosition(IhResetFrame - 1);
    REQUIRE(static_cast<bool>(run.instance->SetTransform(IhTransform(reset))));
    REQUIRE(static_cast<bool>(run.instance->Activate(PlumeResetMode::ResetSystem)));
    const Vec3 lastFloat(static_cast<float>(last.x), static_cast<float>(last.y),
                         static_cast<float>(last.z));
    CHECK(run.instance->PreviousFrame().ownerPosition == lastFloat);
    CHECK(&run.instance->PreviousFrame() != &run.instance->Frame());
    REQUIRE(static_cast<bool>(run.instance->Activate(PlumeResetMode::ResetAll)));
    // 결합 재설정: 이전 값 읽기는 지금 값(마지막으로 모은 frame_)이다.
    CHECK(&run.instance->PreviousFrame() == &run.instance->Frame());
    CHECK(run.instance->Frame().ownerPosition == lastFloat);
    IhModel after(mode);
    for (usize frame = 0; frame < IhAfterResetFrames; ++frame) {
        same = IhStep(run, after, data.emitters[0], frame, IhPosition(frame + IhResetFrame),
                      IhSpeedAfter, frame == 0) &&
               same;
    }

    CHECK(same);
    CHECK(after.Total() > IhModel::BurstCount());
}

// tile rebase(8.19.3절 — PUD146 6): 소유자가 tile 2로 건너간 프레임에 이전 프레임 사본·남은 세계
// 공간 입자가 새 tile로 옮겨지므로, 그 프레임 보간 생성은 옮긴 이전 위치와 새 tile 상대 위치
// 사이에서 하고 남은 입자는 Sf만큼 옮겨진다(모델은 tile 상대 값으로 같은 float 연산을 한다).
TEST(PlumeCook_InterpolatedSpawnHostRebase) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    const PlumeInterpolatedSpawnMode mode = PlumeInterpolatedSpawnMode::Interpolation;
    IhCompile compile(bench, mode);
    REQUIRE(compile.Clean());
    const PlumeCompiledSystemData& data = compile.compiled.data;
    IhRun run(data, mode);
    IhModel model(mode);
    const double tileSize = static_cast<double>(PlumeLwcTileSize);
    const Vec3d far(IhRebaseTiles * tileSize, 0.0, 0.0);
    bool same = true;
    for (usize frame = 0; frame < IhFrames; ++frame) {
        const bool moved = frame >= IhRebaseFrame;
        const Vec3d world = moved ? IhPosition(frame) + far : IhPosition(frame);
        if (frame == IhRebaseFrame) {
            // S = (tile 0 − tile 2) × 크기, float 사본 Sf. 성분마다 tile 차 × 크기라 y·z는 +0이다
            // (-far면 −0이 되어 −0 입자 성분이 런타임과 부호가 갈린다).
            const Vec3d tileDelta(0.0 - IhRebaseTiles, 0.0 - 0.0, 0.0 - 0.0);
            model.Rebase(Vec3(tileDelta * tileSize));
        }

        pct::Need(static_cast<bool>(run.instance->SetTransform(IhTransform(world))),
                  "interpolated host transform failed");
        pct::Need(static_cast<bool>(run.instance->Users().SetFloat(IhSpeedName, IhSpeedBefore)),
                  "interpolated host user value failed");
        pct::Need(static_cast<bool>(run.host.Tick(BenchDeltaTime)),
                  "interpolated host tick failed");
        const Vec3d relative = moved ? world - far : world;
        model.Frame(frame == 0 ? IhShortDelta : BenchDeltaTime, BenchDeltaTime, relative,
                    IhSpeedBefore);
        same = IhSame(run.instance->Emitter(0), data.emitters[0], model, frame) && same;
        CHECK(run.instance->LwcTile() ==
              Vec3(moved ? static_cast<float>(IhRebaseTiles) : 0.0f, 0.0f, 0.0f));
    }

    CHECK(same);
    CHECK(run.instance->TickCount() == static_cast<int32>(IhFrames));
}

// 설정·컴파일 불일치는 그 이미터만 Disabled + 경고다(두 방향 — 08.18.4절).
TEST(PlumeCook_InterpolatedSpawnHostMismatch) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    struct MismatchCase {
        PlumeInterpolatedSpawnMode compiled;
        PlumeInterpolatedSpawnMode setting;
    };

    const MismatchCase cases[] = {
        {PlumeInterpolatedSpawnMode::Interpolation, PlumeInterpolatedSpawnMode::NoInterpolation},
        {PlumeInterpolatedSpawnMode::NoInterpolation, PlumeInterpolatedSpawnMode::Interpolation},
        {PlumeInterpolatedSpawnMode::NoInterpolation, PlumeInterpolatedSpawnMode::RunUpdateScript}};
    for (const MismatchCase& item : cases) {
        IhCompile compile(bench, item.compiled);
        REQUIRE(compile.Clean());
        pct::PlumeCompilerTestLogs logs;
        LogInstallScope installed(logs.logs);
        IhRun run(compile.compiled.data, item.setting);
        CHECK(logs.Count(LogLevel::Warning, IhMismatchTemplate) == 1);
        for (usize frame = 0; frame < IhPauseFrame; ++frame) {
            REQUIRE(static_cast<bool>(run.host.Tick(BenchDeltaTime)));
        }

        CHECK(run.instance->Emitter(0).ExecutionState() == PlumeExecutionState::Disabled);
        CHECK(run.instance->Emitter(0).NumParticles() == 0);
    }

    // 같은 설정이면 경고가 없다.
    IhCompile compile(bench, PlumeInterpolatedSpawnMode::RunUpdateScript);
    REQUIRE(compile.Clean());
    pct::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    IhRun run(compile.compiled.data, PlumeInterpolatedSpawnMode::RunUpdateScript);
    CHECK(logs.Count(LogLevel::Warning, IhMismatchTemplate) == 0);
}

// 설정 simTarget과 컴파일 GPU kernel 유무가 어긋나면 그 이미터만 Disabled + 어긋남 경고다(두 방향 —
// 08.27.4절). 맞으면(Gpu + kernel) PU9c 전이라 GPU 미지원 경고로 Disabled다. kernel 유무는 읽은
// 데이터의 hasGpuKernel만 본다 — 시험은 CPU 컴파일 데이터에 그 칸을 세워 형식 읽기 결과를 흉내 낸다
// (실제 GPU 컴파일·왕복은 PlumeSystemCompileGpuTests).
TEST(PlumeCook_GpuKernelHostMismatch) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    struct GpuCase {
        bool kernel;
        PlumeSimTarget setting;
        usize mismatches;
        usize notSupported;
    };

    const GpuCase cases[] = {{false, PlumeSimTarget::Gpu, 1, 0},
                             {true, PlumeSimTarget::Cpu, 1, 0},
                             {true, PlumeSimTarget::Gpu, 0, 1},
                             {false, PlumeSimTarget::Cpu, 0, 0}};
    for (const GpuCase& item : cases) {
        IhCompile compile(bench, PlumeInterpolatedSpawnMode::NoInterpolation);
        REQUIRE(compile.Clean());
        PlumeCompiledEmitterData& compiled = compile.compiled.data.emitters[0];
        REQUIRE(!compiled.hasGpuKernel);
        compiled.hasGpuKernel = item.kernel;
        pct::PlumeCompilerTestLogs logs;
        LogInstallScope installed(logs.logs);
        IhRun run(compile.compiled.data, PlumeInterpolatedSpawnMode::NoInterpolation, item.setting);
        CHECK(logs.Count(LogLevel::Warning, IhGpuMismatchTemplate) == item.mismatches);
        CHECK(logs.Count(LogLevel::Warning, IhGpuNotSupportedTemplate) == item.notSupported);
        CHECK(logs.Count(LogLevel::Warning, IhMismatchTemplate) == 0);
        for (usize frame = 0; frame < IhPauseFrame; ++frame) {
            REQUIRE(static_cast<bool>(run.host.Tick(BenchDeltaTime)));
        }

        const bool disabled = item.mismatches + item.notSupported > 0;
        CHECK((run.instance->Emitter(0).ExecutionState() == PlumeExecutionState::Disabled) ==
              disabled);
        CHECK((run.instance->Emitter(0).NumParticles() == 0) == disabled);
    }
}

namespace {

// 생성 index·spawn group 한 모드다(8.18.5절 표 첫 두 줄).
void SdGroups(PlumeInterpolatedSpawnMode mode) noexcept {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    IhCompile compile(bench, mode, SdGroupBuild);
    REQUIRE(compile.Clean());
    const PlumeCompiledEmitterData& compiled = compile.compiled.data.emitters[0];
    IhRun run(compile.compiled.data, mode);
    REQUIRE(static_cast<bool>(run.host.Tick(BenchDeltaTime)));
    const PlumeEmitterInstance& emitter = run.instance->Emitter(0);
    int32 total = 0;
    int32 alive = 0;
    for (const SdBurst& burst : SdBursts) {
        total += burst.count;
        alive += burst.count - 1;
    }

    // 버린 행(행 1)도 생성 누계에 든다.
    CHECK(emitter.Frame().totalSpawnedParticles == total);
    REQUIRE(emitter.NumParticles() == alive);
    const ParticleBuffer* buffer = emitter.Particles().CurrentData();
    REQUIRE(buffer != nullptr);
    const PlumeDataSetVariable unique = IhVariable(compiled, IhUniqueIdName);
    const PlumeDataSetVariable tag = IhVariable(compiled, SdTagName);
    const PlumeDataSetVariable group = IhVariable(compiled, IhGroupName);
    const PlumeDataSetVariable updateGroup = IhVariable(compiled, SdUpdateGroupName);
    int32 bases[SdBurstCount] = {-1, -1, -1};
    int32 seen[SdBurstCount] = {};
    for (int32 row = 0; row < alive; ++row) {
        const int32 rowGroup = buffer->Int32Component(group.int32Start)[row];
        const int32 rowTag = buffer->Int32Component(tag.int32Start)[row];
        const int32 rowId = buffer->Int32Component(unique.int32Start)[row];
        usize burst = SdBurstCount;
        for (usize index = 0; index < SdBurstCount; ++index) {
            burst = SdBursts[index].group == rowGroup ? index : burst;
        }

        REQUIRE(burst < SdBurstCount);
        CHECK(rowTag != SdSpawnKilledRow && rowTag >= 0 && rowTag < SdBursts[burst].count);
        // UniqueID = 실행 전 누계 + ExecIndex: 한 생성 정보의 행은 같은 기준이다.
        const int32 base = rowId - rowTag;
        CHECK(bases[burst] < 0 || bases[burst] == base);
        bases[burst] = base;
        ++seen[burst];
        // 독립 입자 갱신은 돌지 않았다(새 입자). 보간 갱신 부분은 그 생성 실행의 그룹을 읽는다.
        const int32 expected =
            mode == PlumeInterpolatedSpawnMode::NoInterpolation ? 0 : SdBursts[burst].group;
        CHECK(buffer->Int32Component(updateGroup.int32Start)[row] == expected);
    }

    // 기준은 생성 정보마다 누계가 이어진다: 기준 차례로 늘어놓으면 0, 앞 수의 합, ...이다.
    int32 next = 0;
    for (usize step = 0; step < SdBurstCount; ++step) {
        usize found = SdBurstCount;
        for (usize index = 0; index < SdBurstCount; ++index) {
            found = bases[index] == next ? index : found;
        }

        REQUIRE(found < SdBurstCount);
        CHECK(seen[found] == SdBursts[found].count - 1);
        next += SdBursts[found].count;
    }

    // 다음 프레임 독립 입자 갱신은 spawn group 0을 읽는다.
    REQUIRE(static_cast<bool>(run.host.Tick(BenchDeltaTime)));
    const ParticleBuffer* later = emitter.Particles().CurrentData();
    REQUIRE(later != nullptr);
    REQUIRE(emitter.NumParticles() == alive);
    for (int32 row = 0; row < alive; ++row) {
        CHECK(later->Int32Component(updateGroup.int32Start)[row] == 0);
    }
}

// 영속 ID 한 모드다(8.18.5절 표 영속 ID·보간 + 영속 ID·acquire tag·죽음 줄).
void SdIds(PlumeInterpolatedSpawnMode mode) noexcept {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    IhCompile compile(bench, mode, SdIdBuild, true);
    REQUIRE(compile.Clean());
    const PlumeCompiledEmitterData& compiled = compile.compiled.data.emitters[0];
    const PlumeDataSetVariable id = IhVariable(compiled, SdIdName);
    const PlumeDataSetVariable tag = IhVariable(compiled, SdTagName);
    IhRun run(compile.compiled.data, mode);
    const bool interpolated = mode != PlumeInterpolatedSpawnMode::NoInterpolation;
    float remainder = 0.0f;
    int32 expectedAlive = 0;
    // 비보간: 지난 프레임에 난 Tag 2 입자(이번 갱신이 죽인다)의 ID다.
    int32 dying = -1;
    int32 lastTag[SdMaxIds] = {};
    int32 acquired = 0;
    bool reused = false;
    bool same = true;
    for (usize frame = 0; frame < SdIdFrames; ++frame) {
        REQUIRE(static_cast<bool>(run.host.Tick(BenchDeltaTime)));
        const int32 tick = static_cast<int32>(frame) + 1;
        EmitterFrame values;
        values.deltaTime = frame == 0 ? IhShortDelta : BenchDeltaTime;
        SpawnRateCall call;
        call.rate = SdIdRate;
        const int32 rateCount = SpawnRateStep(call, values, remainder).info.count;
        REQUIRE(frame > 0 || rateCount == 0);
        const int32 spawned = frame == 0 ? SdIdBurst.count : rateCount;
        const int32 spawnKilled = spawned > SdSpawnKilledRow ? 1 : 0;
        const int32 updateKilled = spawned > SdUpdateKilledTag ? 1 : 0;
        const bool dyingNow = !interpolated && dying >= 0;
        expectedAlive += spawned - spawnKilled - (interpolated ? updateKilled : 0);
        expectedAlive -= dyingNow ? 1 : 0;
        acquired += spawned;

        const PlumeEmitterInstance& emitter = run.instance->Emitter(0);
        const ParticleSet& set = emitter.Particles();
        const ParticleBuffer* buffer = set.CurrentData();
        REQUIRE(buffer != nullptr);
        REQUIRE(emitter.NumParticles() == expectedAlive);
        CHECK(emitter.TickCount() == static_cast<uint32>(tick));
        const int32 table = set.IdTableSize();
        REQUIRE(table <= static_cast<int32>(SdMaxIds));
        CHECK(set.FreeIdCount() + expectedAlive == table);
        const Span<const int32> idToIndex = buffer->IdToIndex();
        REQUIRE(idToIndex.Size() == static_cast<usize>(table));
        bool used[SdMaxIds] = {};
        int32 newborn = 0;
        int32 nextDying = -1;
        for (int32 row = 0; row < expectedAlive; ++row) {
            const int32 index = buffer->Int32Component(id.int32Start)[row];
            const int32 acquireTag = buffer->Int32Component(id.int32Start + 1)[row];
            const int32 rowTag = buffer->Int32Component(tag.int32Start)[row];
            REQUIRE(index >= 0 && index < table);
            same = !used[index] && idToIndex[static_cast<usize>(index)] == row && same;
            used[index] = true;
            if (acquireTag == tick) {
                ++newborn;
                same = rowTag != SdSpawnKilledRow &&
                       (!interpolated || rowTag != SdUpdateKilledTag) && same;
                nextDying = rowTag == SdUpdateKilledTag ? index : nextDying;
            }
        }

        int32 mapped = 0;
        for (const int32 entry : idToIndex) {
            mapped += entry >= 0 ? 1 : 0;
        }

        CHECK(mapped == expectedAlive);
        CHECK(newborn == spawned - spawnKilled - (interpolated ? updateKilled : 0));
        // 이번 프레임 생성 ID: 처음 쓰는 ID가 아니면 재사용이고 tag는 이번 tick이라 앞과 다르다.
        const Span<const int32> fresh = set.SpawnedIds();
        REQUIRE(fresh.Size() == static_cast<usize>(spawned));
        bool dyingReused = false;
        for (const int32 index : fresh) {
            REQUIRE(index >= 0 && index < static_cast<int32>(SdMaxIds));
            if (lastTag[index] != 0) {
                reused = true;
                CHECK(lastTag[index] != tick);
            }

            lastTag[index] = tick;
            dyingReused = dyingReused || index == dying;
        }

        // 비보간: 같은 프레임 갱신이 죽인 ID는 스택 위에 있어 뒤 생성이 먼저 쓴다.
        if (dyingNow && spawned > 0) {
            CHECK(dyingReused);
        }

        dying = interpolated ? -1 : nextDying;
    }

    CHECK(same);
    CHECK(reused);
    CHECK(run.instance->Emitter(0).Particles().IdTableSize() < acquired);
}

} // namespace

// 생성 index·spawn group(독립 갱신): 생성 정보 셋의 UniqueID 기준은 누계가 이어지고(생성이 죽인
// 행도 센다), 행의 Emitter.SpawnGroup은 그 생성 정보 값, 독립 입자 갱신은 0이다.
TEST(PlumeCook_SpawnDetailsIndexAndGroups) {
    SdGroups(PlumeInterpolatedSpawnMode::NoInterpolation);
}

// 생성 index·spawn group(보간): 같은 기준이고, 갱신 부분은 그 생성 실행의 그룹을 읽는다.
TEST(PlumeCook_SpawnDetailsInterpolatedGroups) {
    SdGroups(PlumeInterpolatedSpawnMode::Interpolation);
}

// 영속 ID(독립 갱신): ID 유일·idToIndex 압축·free 수, 새 입자 tag = tick(첫 tick 1), 같은 프레임
// 갱신 죽음 → 생성 재사용, 재사용 ID의 tag는 다르다.
TEST(PlumeCook_SpawnDetailsPersistentIds) {
    SdIds(PlumeInterpolatedSpawnMode::NoInterpolation);
}

// 영속 ID(보간): 생성 부분 죽음·갱신 부분 죽음의 ID가 그 실행 안에서 돌아가 다음 실행이 다시
// 쓴다(ID 표가 받은 ID 수보다 작다). 생성 부분 죽음은 갱신 부분이 되살리지 않는다.
TEST(PlumeCook_SpawnDetailsInterpolatedPersistentIds) {
    SdIds(PlumeInterpolatedSpawnMode::Interpolation);
}

} // namespace rocks::plume_cook_test
