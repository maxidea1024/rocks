#pragma once

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeControlColumns.h>
#include <Plume/PlumeEngineConstants.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeSimSeeds.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeVm/PlumeVmProgramBuilder.h>

#include <stdio.h>
#include <string.h>

// 손으로 조립한 시스템이다(PlumeVmProgramBuilder — Docs/Design/Plume/08-Simulation/
// 08.16-Pu5bSimulationCore.ko.md 8.16.9절의 런타임 시험). 시스템 생성·갱신이 매개변수 열(시드·tick·
// 인스턴스 수·User 상태 둘·나이)과 dt uniform을 인스턴스 열에 옮기고 갱신은 프레임 수 열을 1
// 늘린다. spawnInfo면 User.SpawnCount·User.SpawnGroup을 이미터 A 생성 정보 열에 옮긴다. 켜진
// 이미터는 손 조립 입자 스크립트(생성: 태그 = 생성 누계 + 행, 묶음 값·나이 probe·VM 난수, 갱신:
// 나이
// += dt, 수명이 지나면 버림)를 가진다. mirroredSpawnInfo면 둘째 생성 정보(count =
// −User.SpawnCount)를 더한다. PU5b2 묶음 시험과 PU5b3 이미터·호스트 시험이 함께 쓴다.
namespace rocks::plume_hand_test {

// 손 조립 시험이 함께 쓰는 allocator다(모듈 소스 하나 — 헤더 static은 공유 라이브러리마다 따로
// 생긴다).
ROCKS_PLUMETESTFIXTURES_API Allocator& TestAllocator() noexcept;

inline void Need(bool condition, const char* message) noexcept {
    if (!condition) {
        platform::Fatal(message);
    }
}

// 인스턴스 layout 성분 자리다(int32: 실행 상태 둘·태그(시드)·tick·인스턴스 수·프레임 수, float:
// 나이·dt). spawnInfo면 그 뒤에 생성 정보(float 둘 → int 둘)가 붙고, mirroredSpawnInfo면 둘째
// 생성 정보가 또 붙는다.
inline constexpr uint16 StateInt = 0;
inline constexpr uint16 EmitterStateInt = 1;
inline constexpr uint16 TagInt = 2;
inline constexpr uint16 TickInt = 3;
inline constexpr uint16 CountInt = 4;
inline constexpr uint16 FramesInt = 5;
inline constexpr uint16 InstanceInts = 6;
inline constexpr uint16 AgeFloat = 0;
inline constexpr uint16 DtFloat = 1;
inline constexpr uint16 InstanceFloats = 2;
inline constexpr uint16 SpawnInfoFloats = 2;
inline constexpr uint16 SpawnInfoInts = 2;
// 매개변수 성분 자리다(int32: 시드·tick·인스턴스 수·User 상태 둘(·User 생성 수·묶음), float: 나이).
inline constexpr uint16 SeedParameter = 0;
inline constexpr uint16 TickParameter = 1;
inline constexpr uint16 CountParameter = 2;
inline constexpr uint16 StateParameter = 3;
inline constexpr uint16 EmitterStateParameter = 4;
inline constexpr uint16 SpawnCountParameter = 5;
inline constexpr uint16 SpawnGroupParameter = 6;
inline constexpr uint16 ParameterInts = 5;
inline constexpr uint16 AgeParameter = 0;
inline constexpr uint16 ParameterFloats = 1;
// A.ExecutionState 변수 번호와 float 변수(System.Age) 번호다.
inline constexpr int32 EmitterStateVariable = 1;
inline constexpr int32 AgeVariable = 6;
inline constexpr int32 OutOfRangeVariable = 99;

// 입자 layout 성분 자리다(float: 나이·이미터 나이 probe·난수, int32: 태그·묶음(·ID 둘)).
inline constexpr uint16 ParticleAgeFloat = 0;
inline constexpr uint16 ParticleEmitterAgeFloat = 1;
inline constexpr uint16 ParticleNoiseFloat = 2;
inline constexpr uint16 ParticleFloats = 3;
inline constexpr uint16 ParticleTagInt = 0;
inline constexpr uint16 ParticleGroupInt = 1;
inline constexpr uint16 ParticleIdInt = 2;
inline constexpr uint16 ParticleInts = 2;
inline constexpr uint16 ParticleIdInts = 2;
// 입자 수명 기본값이다(갱신이 나이 ≥ 수명인 입자를 버린다).
inline constexpr float HandLifetime = 1.0f;

// positions 옵션의 position 열이다(인스턴스 System.Where·입자 Particles.Position — 생성이 이 값을
// 쓰고 갱신은 그대로 옮긴다. tile rebase 시험이 옮겨진 값을 본다).
inline constexpr uint16 HandPositionComponents = 3;
// 입자 position 열 수다(Particles.Position·Particles.PreviousPosition — rebase가 position 타입 열을
// 모두 옮기는지 본다).
inline constexpr uint16 HandParticlePositionColumns = 2;
inline constexpr uint16 HandParticlePositionFloats =
    HandPositionComponents * HandParticlePositionColumns;
inline constexpr float HandPosition[HandPositionComponents] = {10.0f, -20.0f, 30.0f};
// ID 표 밖 ID다(ParticleFault::UpdateBadId).
inline constexpr int32 BadParticleId = 1 << 20;

inline constexpr float FrameDelta = 1.0f / 60.0f;
// float quiet NaN·+무한의 bit다(dt 계약 위반 시험).
inline constexpr uint32 QuietNaNBits = 0x7FC00000u;
inline constexpr uint32 InfinityBits = 0x7F800000u;
inline constexpr float TinyDelta = 1.0e-9f;
inline constexpr float ShortDelta = 0.0001f;
inline constexpr int32 SystemSeed = 1000;
inline constexpr int32 OffsetStep = 10;
inline constexpr uint64 HostSeed = 7;

inline constexpr const char* DisabledTemplate = "System batch disabled: {Reason} ({Error})";
inline constexpr const char* GpuTemplate =
    "Emitter {Name} uses GPU simulation, which is not supported yet; the emitter is disabled";
// 설정 simTarget과 컴파일 GPU kernel 유무가 어긋남(08.27.4절).
inline constexpr const char* GpuMismatchTemplate =
    "Emitter {Name} simulation target does not match its compiled GPU kernel; the emitter is "
    "disabled";
inline constexpr const char* InterpolatedTemplate =
    "Emitter {Name} interpolated spawn setting does not match its compiled spawn script; it is "
    "disabled";
inline constexpr const char* EmitterFailedTemplate =
    "Emitter {Name} was disabled: {Reason} ({Error})";
inline constexpr const char* LimitTemplate =
    "Emitter {Name} tried to exceed the CPU particle limit (limit {Limit}, requested "
    "{Requested}); new particles are skipped";

enum class ScriptFault : uint8 {
    None,
    DropRows,  // acquire_index로 모든 행을 버린다(실행 보고 행 수 ≠ 실행 행 수)
    SkipColumn // 프레임 수 열을 쓰지 않는다(묶음 만들기 CorruptData)
};

// 손 조립 입자 스크립트의 바꿀 자리다.
enum class ParticleFault : uint8 {
    None,
    SpawnReadsInput,   // 생성이 입력 행을 읽는다(Create CorruptData)
    UpdateExternal,    // 갱신에 externals에 없는 외부 함수 선언(Create CorruptData)
    UpdateParameters,  // 갱신에 매개변수 데이터셋(Create CorruptData)
    UpdateBadInputs,   // 갱신 입력 열 수가 layout과 다르다(Create CorruptData)
    UpdateBadId,       // 갱신 update_id가 ID 표 밖 ID를 쓴다(persistentIds — 실행 CorruptData)
    UpdateSkipsColumn, // 갱신이 노이즈 열을 쓰지 않는다(Create CorruptData)
    UpdateWithoutId,   // 영속 ID layout인데 갱신이 update_id를 쓰지 않는다(Create CorruptData)
    UpdateStrayId,     // 영속 ID 없는 layout에서 갱신이 update_id를 쓴다(Create CorruptData)
    SpawnDropsHalf     // 생성이 홀수 행을 버린다(생성 누계는 실행 행 수만큼)
};

// 조립 시스템의 바꿀 자리다(음성 시험).
struct HandOptions {
    ScriptFault updateFault = ScriptFault::None;
    bool secondEmitter = false; // 실행 상태 열이 없는 이미터 B
    bool firstEnabled = true;
    bool truncateSpawn = false;
    uint32 extraUniforms = 0;
    int32 systemStateColumn = 0;
    int32 emitterStateColumn = EmitterStateVariable;
    bool spawnInfoOnInt = false; // 생성 정보로 int 열 하나를 가리킨다
    bool dropAgeParameter = false;
    bool spawnExternal = false; // 시스템 생성에 externals에 없는 외부 함수 선언
    int32 secondEmitterColumn = PlumeNoControlColumn; // 이미터 B의 실행 상태 열
    bool spawnInfo = false;         // 이미터 A 생성 정보 열(User.SpawnCount·User.SpawnGroup)
    bool mirroredSpawnInfo = false; // spawnInfo 뒤 둘째 생성 정보(count = −User.SpawnCount)
    bool persistentIds = false;     // 입자 영속 ID(Particles.ID)
    ParticleFault particleFault = ParticleFault::None;
    float lifetime = HandLifetime;
    bool positions = false; // position 열(인스턴스 System.Where·입자 Particles.Position)
};

inline int32 EngineIndex(StringView name) noexcept {
    const Span<const PlumeEngineConstant> constants = PlumeEngineConstants();
    for (usize index = 0; index < constants.Size(); ++index) {
        if (constants[index].name == name) {
            return static_cast<int32>(index);
        }
    }

    platform::Fatal("Plume hand test engine constant is missing");
}

// 시스템 스크립트를 조립한다: 매개변수(시드·tick·인스턴스 수·User 상태 둘·나이(·생성 수·묶음))와
// uniform 0(dt)을 인스턴스 열로 옮기고, 프레임 수 열은 생성 0·갱신 입력 + 1이다.
inline void BuildScript(bool update, ScriptFault fault, bool external, uint16 spawnInfos,
                        bool positions, Array<uint8>& out) noexcept {
    const bool spawnInfo = spawnInfos > 0;
    PlumeVmProgramBuilder builder;
    if (external) {
        (void)builder.AddExternal(0, "BatchTestExternal", 0, 0);
    }

    const uint16 positionStart = static_cast<uint16>(InstanceFloats + spawnInfos * SpawnInfoFloats);
    const uint16 floats =
        static_cast<uint16>(positionStart + (positions ? HandPositionComponents : 0));
    const uint16 intCount = static_cast<uint16>(InstanceInts + spawnInfos * SpawnInfoInts);
    const uint16 parameterInts =
        static_cast<uint16>(spawnInfo ? ParameterInts + SpawnInfoInts : ParameterInts);
    const uint16 instances = builder.AddDataSet({{floats, intCount, 0}, {floats, intCount, 0}});
    const uint16 parameters = builder.AddDataSet({{ParameterFloats, parameterInts, 0}, {0, 0, 0}});
    uint16 ints[InstanceInts] = {};
    for (uint16& value : ints) {
        value = builder.AddRegister();
    }

    builder.Emit(PlumeVmOp::InputDataInt32, {parameters, StateParameter, ints[StateInt]});
    builder.Emit(PlumeVmOp::InputDataInt32,
                 {parameters, EmitterStateParameter, ints[EmitterStateInt]});
    builder.Emit(PlumeVmOp::InputDataInt32, {parameters, SeedParameter, ints[TagInt]});
    builder.Emit(PlumeVmOp::InputDataInt32, {parameters, TickParameter, ints[TickInt]});
    builder.Emit(PlumeVmOp::InputDataInt32, {parameters, CountParameter, ints[CountInt]});
    if (update) {
        builder.Emit(PlumeVmOp::InputDataInt32, {instances, FramesInt, ints[FramesInt]});
        builder.Emit(PlumeVmOp::AddI, {ints[FramesInt], builder.LiteralInt(1), ints[FramesInt]});
    } else {
        builder.Emit(PlumeVmOp::AddI,
                     {builder.LiteralInt(0), builder.LiteralInt(0), ints[FramesInt]});
    }

    const uint16 age = builder.AddRegister();
    const uint16 delta = builder.AddRegister();
    builder.Emit(PlumeVmOp::InputDataFloat, {parameters, AgeParameter, age});
    builder.Emit(PlumeVmOp::Add, {builder.Uniform(0), builder.LiteralFloat(0.0f), delta});
    const uint16 spawnCount = builder.AddRegister();
    const uint16 spawnGroup = builder.AddRegister();
    const uint16 zero = builder.AddRegister();
    if (spawnInfo) {
        builder.Emit(PlumeVmOp::InputDataInt32, {parameters, SpawnCountParameter, spawnCount});
        builder.Emit(PlumeVmOp::InputDataInt32, {parameters, SpawnGroupParameter, spawnGroup});
        builder.Emit(PlumeVmOp::Add,
                     {builder.LiteralFloat(0.0f), builder.LiteralFloat(0.0f), zero});
    }

    // 출력 앞에 행 확보가 있어야 한다(VM 로드 규칙). DropRows는 모든 행을 버린다.
    const int32 keep = fault == ScriptFault::DropRows ? 0 : -1;
    builder.Emit(PlumeVmOp::AcquireIndex, {instances, builder.LiteralInt(keep)});

    for (uint16 component = 0; component < InstanceInts; ++component) {
        if (fault == ScriptFault::SkipColumn && component == FramesInt) {
            continue;
        }

        builder.Emit(PlumeVmOp::OutputDataInt32, {instances, component, ints[component]});
    }

    builder.Emit(PlumeVmOp::OutputDataFloat, {instances, AgeFloat, age});
    builder.Emit(PlumeVmOp::OutputDataFloat, {instances, DtFloat, delta});
    if (spawnInfo) {
        builder.Emit(PlumeVmOp::OutputDataFloat, {instances, InstanceFloats, zero});
        builder.Emit(PlumeVmOp::OutputDataFloat,
                     {instances, static_cast<uint16>(InstanceFloats + 1), zero});
        builder.Emit(PlumeVmOp::OutputDataInt32, {instances, InstanceInts, spawnCount});
        builder.Emit(PlumeVmOp::OutputDataInt32,
                     {instances, static_cast<uint16>(InstanceInts + 1), spawnGroup});
    }

    if (spawnInfos > 1) {
        const uint16 negated = builder.AddRegister();
        builder.Emit(PlumeVmOp::SubI, {builder.LiteralInt(0), spawnCount, negated});
        const uint16 floatStart = static_cast<uint16>(InstanceFloats + SpawnInfoFloats);
        const uint16 intStart = static_cast<uint16>(InstanceInts + SpawnInfoInts);
        builder.Emit(PlumeVmOp::OutputDataFloat, {instances, floatStart, zero});
        builder.Emit(PlumeVmOp::OutputDataFloat,
                     {instances, static_cast<uint16>(floatStart + 1), zero});
        builder.Emit(PlumeVmOp::OutputDataInt32, {instances, intStart, negated});
        builder.Emit(PlumeVmOp::OutputDataInt32,
                     {instances, static_cast<uint16>(intStart + 1), spawnGroup});
    }

    // position 열: 생성은 HandPosition, 갱신은 입력을 그대로 옮긴다.
    for (uint16 component = 0; positions && component < HandPositionComponents; ++component) {
        const uint16 value = builder.AddRegister();
        const uint16 column = static_cast<uint16>(positionStart + component);
        if (update) {
            builder.Emit(PlumeVmOp::InputDataFloat, {instances, column, value});
        } else {
            builder.Emit(PlumeVmOp::Add, {builder.LiteralFloat(HandPosition[component]),
                                          builder.LiteralFloat(0.0f), value});
        }

        builder.Emit(PlumeVmOp::OutputDataFloat, {instances, column, value});
    }

    builder.Emit(PlumeVmOp::Done, {});
    builder.SetUniformCount(1);
    Need(static_cast<bool>(builder.Finish(out)), "Plume hand test script was not assembled");
}

inline void AddParameter(PlumeCompiledScriptData& script, StringView name, PlumeTypeId type,
                         PlumeUniformSourceKind kind, int32 index) noexcept {
    // half 성분은 float 열이다(컴파일러의 매개변수 layout과 같다 — PUD548).
    Need(static_cast<bool>(script.parameterLayout.AddVariable(name, type, PlumeHalfColumns::Float)),
         "Plume hand test parameter layout failed");
    PlumeCompiledParameterData parameter(TestAllocator());
    Need(static_cast<bool>(parameter.name.TryAssign(name)), "parameter name failed");
    parameter.type = type;
    parameter.source = {kind, index, -1};
    Need(static_cast<bool>(script.parameters.TryPushBack(Move(parameter))), "parameter failed");
}

// 엔진 상수 uniform 하나를 slot에 둔다(이미터는 스크립트 이미터 — −1).
inline void AddEngineUniform(PlumeCompiledScriptData& script, StringView name, PlumeTypeId type,
                             uint32 slot) noexcept {
    PlumeCompiledUniformData uniform(TestAllocator());
    Need(static_cast<bool>(uniform.name.TryAssign(name)), "uniform name failed");
    uniform.type = type;
    uniform.firstSlot = slot;
    uniform.slotCount = 1;
    uniform.source = {PlumeUniformSourceKind::Engine, EngineIndex(name), -1};
    Need(static_cast<bool>(script.uniforms.TryPushBack(Move(uniform))), "uniform failed");
}

inline uint16 SpawnInfoCount(const HandOptions& options) noexcept {
    if (!options.spawnInfo) {
        return 0;
    }

    return options.mirroredSpawnInfo ? 2 : 1;
}

inline void FillScript(PlumeCompiledScriptData& script, PlumeScriptRole role, bool update,
                       const HandOptions& options) noexcept {
    script.role = role;
    Array<uint8> bytes(TestAllocator());
    BuildScript(update, update ? options.updateFault : ScriptFault::None,
                !update && options.spawnExternal, SpawnInfoCount(options), options.positions,
                bytes);
    if (!update && options.truncateSpawn) {
        Need(static_cast<bool>(bytes.TryResize(bytes.Size() / 2)), "truncate failed");
    }

    Need(static_cast<bool>(script.bytecode.TryAppend(bytes.View())), "bytecode failed");
    AddEngineUniform(script, "Engine.DeltaTime", PlumeTypes::Float, 0);
    AddParameter(script, "Engine.System.RandomSeed", PlumeTypes::Int,
                 PlumeUniformSourceKind::Engine, EngineIndex("Engine.System.RandomSeed"));
    AddParameter(script, "Engine.System.TickCount", PlumeTypes::Int, PlumeUniformSourceKind::Engine,
                 EngineIndex("Engine.System.TickCount"));
    AddParameter(script, "Engine.NumSystemInstances", PlumeTypes::Int,
                 PlumeUniformSourceKind::Engine, EngineIndex("Engine.NumSystemInstances"));
    AddParameter(script, "User.State", PlumeTypes::Int, PlumeUniformSourceKind::User, 0);
    AddParameter(script, "User.EmitterState", PlumeTypes::Int, PlumeUniformSourceKind::User, 1);
    if (!options.dropAgeParameter) {
        AddParameter(script, "Engine.System.Age", PlumeTypes::Float, PlumeUniformSourceKind::Engine,
                     EngineIndex("Engine.System.Age"));
    }

    if (options.spawnInfo) {
        AddParameter(script, "User.SpawnCount", PlumeTypes::Int, PlumeUniformSourceKind::User, 2);
        AddParameter(script, "User.SpawnGroup", PlumeTypes::Int, PlumeUniformSourceKind::User, 3);
    }

    script.stats.uniformCount = 1 + options.extraUniforms;
}

inline Array<uint8> FinishParticleProgram(PlumeVmProgramBuilder& builder,
                                          uint32 uniformCount) noexcept {
    builder.Emit(PlumeVmOp::Done, {});
    builder.SetUniformCount(uniformCount);
    Array<uint8> bytes(TestAllocator());
    Need(static_cast<bool>(builder.Finish(bytes)), "Plume hand test particle script failed");
    return bytes;
}

// 입자 생성이다: 태그 = Engine.Emitter.TotalSpawnedParticles(uniform 0) + 행, 묶음 =
// Emitter.SpawnGroup(1), 이미터 나이 probe = Emitter.Age(2), 난수 = VM random, 나이 0(·영속 ID).
inline void BuildParticleSpawn(const HandOptions& options,
                               PlumeCompiledScriptData& script) noexcept {
    const bool ids = options.persistentIds;
    const uint16 ints = static_cast<uint16>(ids ? ParticleInts + ParticleIdInts : ParticleInts);
    const bool reads = options.particleFault == ParticleFault::SpawnReadsInput;
    const uint16 floatCount =
        static_cast<uint16>(ParticleFloats + (options.positions ? HandParticlePositionFloats : 0));
    PlumeVmProgramBuilder builder;
    const uint16 particles = builder.AddDataSet(
        {{reads ? floatCount : uint16(0), reads ? ints : uint16(0), 0}, {floatCount, ints, 0}});
    const uint16 tag = builder.AddRegister();
    const uint16 group = builder.AddRegister();
    const uint16 emitterAge = builder.AddRegister();
    const uint16 noise = builder.AddRegister();
    const uint16 age = builder.AddRegister();
    const uint16 id = builder.AddRegister();
    const uint16 idTag = builder.AddRegister();
    const uint16 keep = builder.AddRegister();
    builder.Emit(PlumeVmOp::ExecIndex, {tag});
    builder.Emit(PlumeVmOp::AddI, {tag, builder.Uniform(0), tag});
    builder.Emit(PlumeVmOp::AddI, {builder.Uniform(1), builder.LiteralInt(0), group});
    builder.Emit(PlumeVmOp::Add, {builder.Uniform(2), builder.LiteralFloat(0.0f), emitterAge});
    builder.Emit(PlumeVmOp::Random, {builder.LiteralFloat(1.0f), noise});
    if (reads) {
        builder.Emit(PlumeVmOp::InputDataFloat, {particles, ParticleAgeFloat, age});
    } else {
        builder.Emit(PlumeVmOp::Add, {builder.LiteralFloat(0.0f), builder.LiteralFloat(0.0f), age});
    }

    if (ids) {
        builder.Emit(PlumeVmOp::AcquireId, {particles, id, idTag});
    }

    if (options.particleFault == ParticleFault::SpawnDropsHalf) {
        // 홀수 행을 버린다: keep = (행 & 1) == 0.
        const uint16 index = builder.AddRegister();
        const uint16 odd = builder.AddRegister();
        builder.Emit(PlumeVmOp::ExecIndex, {index});
        builder.Emit(PlumeVmOp::BitAnd, {index, builder.LiteralInt(1), odd});
        builder.Emit(PlumeVmOp::CmpEqI, {odd, builder.LiteralInt(0), keep});
        builder.Emit(PlumeVmOp::AcquireIndex, {particles, keep});
    } else {
        builder.Emit(PlumeVmOp::AcquireIndex, {particles, builder.LiteralInt(-1)});
    }

    builder.Emit(PlumeVmOp::OutputDataFloat, {particles, ParticleAgeFloat, age});
    builder.Emit(PlumeVmOp::OutputDataFloat, {particles, ParticleEmitterAgeFloat, emitterAge});
    builder.Emit(PlumeVmOp::OutputDataFloat, {particles, ParticleNoiseFloat, noise});
    for (uint16 component = 0; options.positions && component < HandParticlePositionFloats;
         ++component) {
        const uint16 value = builder.AddRegister();
        builder.Emit(PlumeVmOp::Add,
                     {builder.LiteralFloat(HandPosition[component % HandPositionComponents]),
                      builder.LiteralFloat(0.0f), value});
        builder.Emit(PlumeVmOp::OutputDataFloat,
                     {particles, static_cast<uint16>(ParticleFloats + component), value});
    }

    builder.Emit(PlumeVmOp::OutputDataInt32, {particles, ParticleTagInt, tag});
    builder.Emit(PlumeVmOp::OutputDataInt32, {particles, ParticleGroupInt, group});
    if (ids) {
        builder.Emit(PlumeVmOp::OutputDataInt32, {particles, ParticleIdInt, id});
        builder.Emit(PlumeVmOp::OutputDataInt32,
                     {particles, static_cast<uint16>(ParticleIdInt + 1), idTag});
        builder.Emit(PlumeVmOp::UpdateId, {particles, id});
    }

    const Array<uint8> bytes = FinishParticleProgram(builder, 3);
    Need(static_cast<bool>(script.bytecode.TryAppend(bytes.View())), "bytecode failed");
    script.role = PlumeScriptRole::ParticleSpawn;
    AddEngineUniform(script, "Engine.Emitter.TotalSpawnedParticles", PlumeTypes::Int, 0);
    AddEngineUniform(script, "Emitter.SpawnGroup", PlumeTypes::Int, 1);
    AddEngineUniform(script, "Emitter.Age", PlumeTypes::Float, 2);
    script.stats.uniformCount = 3;
}

// 입자 갱신이다: 나이 += Engine.DeltaTime(uniform 0), 나이 < 수명인 행만 남기고 나머지 열은
// 그대로(·영속 ID 갱신).
inline void BuildParticleUpdate(const HandOptions& options,
                                PlumeCompiledScriptData& script) noexcept {
    const bool ids = options.persistentIds;
    const uint16 ints = static_cast<uint16>(ids ? ParticleInts + ParticleIdInts : ParticleInts);
    const uint16 inputInts = options.particleFault == ParticleFault::UpdateBadInputs
                                 ? static_cast<uint16>(ints + 1)
                                 : ints;
    PlumeVmProgramBuilder builder;
    if (options.particleFault == ParticleFault::UpdateExternal) {
        (void)builder.AddExternal(0, "ParticleTestExternal", 0, 0);
    }

    const uint16 floatCount =
        static_cast<uint16>(ParticleFloats + (options.positions ? HandParticlePositionFloats : 0));
    const uint16 particles =
        builder.AddDataSet({{floatCount, inputInts, 0}, {floatCount, ints, 0}});
    uint16 floats[ParticleFloats + HandParticlePositionFloats] = {};
    for (uint16 component = 0; component < floatCount; ++component) {
        floats[component] = builder.AddRegister();
        builder.Emit(PlumeVmOp::InputDataFloat, {particles, component, floats[component]});
    }

    uint16 intRegisters[ParticleInts + ParticleIdInts] = {};
    for (uint16 component = 0; component < ints; ++component) {
        intRegisters[component] = builder.AddRegister();
        builder.Emit(PlumeVmOp::InputDataInt32, {particles, component, intRegisters[component]});
    }

    const uint16 keep = builder.AddRegister();
    builder.Emit(PlumeVmOp::Add,
                 {floats[ParticleAgeFloat], builder.Uniform(0), floats[ParticleAgeFloat]});
    builder.Emit(PlumeVmOp::CmpLt,
                 {floats[ParticleAgeFloat], builder.LiteralFloat(options.lifetime), keep});
    builder.Emit(PlumeVmOp::AcquireIndex, {particles, keep});
    for (uint16 component = 0; component < floatCount; ++component) {
        if (options.particleFault == ParticleFault::UpdateSkipsColumn &&
            component == ParticleNoiseFloat) {
            continue;
        }

        builder.Emit(PlumeVmOp::OutputDataFloat, {particles, component, floats[component]});
    }

    for (uint16 component = 0; component < ints; ++component) {
        builder.Emit(PlumeVmOp::OutputDataInt32, {particles, component, intRegisters[component]});
    }

    if (!ids && options.particleFault == ParticleFault::UpdateStrayId) {
        builder.Emit(PlumeVmOp::UpdateId, {particles, intRegisters[ParticleTagInt]});
    }

    if (ids && options.particleFault != ParticleFault::UpdateWithoutId) {
        const uint16 updated = options.particleFault == ParticleFault::UpdateBadId
                                   ? builder.LiteralInt(BadParticleId)
                                   : intRegisters[ParticleIdInt];
        builder.Emit(PlumeVmOp::UpdateId, {particles, updated});
    }

    const Array<uint8> bytes = FinishParticleProgram(builder, 1);
    Need(static_cast<bool>(script.bytecode.TryAppend(bytes.View())), "bytecode failed");
    script.role = PlumeScriptRole::ParticleUpdate;
    AddEngineUniform(script, "Engine.DeltaTime", PlumeTypes::Float, 0);
    script.stats.uniformCount = 1;
    if (options.particleFault == ParticleFault::UpdateParameters) {
        AddParameter(script, "User.State", PlumeTypes::Float, PlumeUniformSourceKind::User, 0);
    }
}

inline void FillParticles(PlumeCompiledEmitterData& emitter, const HandOptions& options) noexcept {
    PlumeDataSetLayout& layout = emitter.particleLayout;
    for (const StringView name : {"Particles.Age", "Particles.EmitterAge", "Particles.Noise"}) {
        Need(static_cast<bool>(layout.AddVariable(name, PlumeTypes::Float)), "particle layout");
    }

    if (options.positions) {
        for (const StringView name : {"Particles.Position", "Particles.PreviousPosition"}) {
            Need(static_cast<bool>(layout.AddVariable(name, PlumeTypes::Position)),
                 "particle layout");
        }
    }

    for (const StringView name : {"Particles.Tag", "Particles.Group"}) {
        Need(static_cast<bool>(layout.AddVariable(name, PlumeTypes::Int)), "particle layout");
    }

    if (options.persistentIds) {
        Need(static_cast<bool>(layout.AddVariable("Particles.ID", PlumeTypes::Id)),
             "particle layout");
        layout.SetRequiresPersistentIds(true);
        emitter.persistentIds = true;
    }

    BuildParticleSpawn(options, emitter.particleSpawn);
    BuildParticleUpdate(options, emitter.particleUpdate);
}

inline void AddEmitter(PlumeCompiledSystemData& data, StringView name, bool enabled,
                       int32 stateColumn, const HandOptions& options) noexcept {
    auto emitter = data.emitters.TryEmplaceBack();
    Need(static_cast<bool>(emitter), "emitter failed");
    Need(static_cast<bool>(emitter.Value()->name.TryAssign(name)), "emitter name failed");
    emitter.Value()->enabled = enabled;
    emitter.Value()->executionState = stateColumn;
    if (enabled) {
        FillParticles(*emitter.Value(), options);
        // 실행 순서는 켜진 이미터의 순열이다(묶음 Initialize 계약 — 08.21.4절). slot 차례로 둔다.
        Need(static_cast<bool>(
                 data.emitterOrder.TryPushBack(static_cast<int32>(data.emitters.Size() - 1))),
             "emitter order failed");
    }
}

inline void AddUserName(PlumeCompiledSystemData& data, StringView name) noexcept {
    auto added = data.userNames.TryEmplaceBack(TestAllocator());
    Need(static_cast<bool>(added) && static_cast<bool>(added.Value()->TryAssign(name)),
         "user name failed");
}

// 조립 시스템이다(이미터 A — 실행 상태 열 A.ExecutionState, spawnInfo면 생성 정보 A.SpawnInfo).
inline void MakeSystem(PlumeCompiledSystemData& data, const HandOptions& options = {}) noexcept {
    for (const StringView name : {"System.ExecutionState", "A.ExecutionState", "System.Tag",
                                  "System.Tick", "System.Count", "System.Frames"}) {
        Need(static_cast<bool>(data.instanceLayout.AddVariable(name, PlumeTypes::Int)),
             "instance layout failed");
    }

    for (const StringView name : {"System.Age", "System.Dt"}) {
        Need(static_cast<bool>(data.instanceLayout.AddVariable(name, PlumeTypes::Float)),
             "instance layout failed");
    }

    int32 spawnInfoVariable = -1;
    if (options.spawnInfo) {
        auto type = PlumeTypeRegistry::Find(PlumeSpawnInfoTypeName);
        Need(static_cast<bool>(type), "spawn info type is missing");
        auto added = data.instanceLayout.AddVariable("A.SpawnInfo", type.Value());
        Need(static_cast<bool>(added), "instance layout failed");
        spawnInfoVariable = added.Value();
    }

    int32 mirroredVariable = -1;
    if (options.spawnInfo && options.mirroredSpawnInfo) {
        auto type = PlumeTypeRegistry::Find(PlumeSpawnInfoTypeName);
        Need(static_cast<bool>(type), "spawn info type is missing");
        auto added = data.instanceLayout.AddVariable("A.MirroredSpawnInfo", type.Value());
        Need(static_cast<bool>(added), "instance layout failed");
        mirroredVariable = added.Value();
    }

    if (options.positions) {
        Need(static_cast<bool>(
                 data.instanceLayout.AddVariable("System.Where", PlumeTypes::Position)),
             "instance layout failed");
    }

    data.systemExecutionState = options.systemStateColumn;
    FillScript(data.systemSpawn, PlumeScriptRole::SystemSpawn, false, options);
    FillScript(data.systemUpdate, PlumeScriptRole::SystemUpdate, true, options);
    AddUserName(data, "User.State");
    AddUserName(data, "User.EmitterState");
    if (options.spawnInfo) {
        AddUserName(data, "User.SpawnCount");
        AddUserName(data, "User.SpawnGroup");
    }

    AddEmitter(data, "A", options.firstEnabled, options.emitterStateColumn, options);
    if (options.spawnInfoOnInt) {
        Need(static_cast<bool>(data.emitters[0].spawnInfos.TryPushBack(TagInt)), "info failed");
    }

    if (options.spawnInfo) {
        Need(static_cast<bool>(data.emitters[0].spawnInfos.TryPushBack(spawnInfoVariable)),
             "info failed");
    }

    if (mirroredVariable >= 0) {
        Need(static_cast<bool>(data.emitters[0].spawnInfos.TryPushBack(mirroredVariable)),
             "info failed");
    }

    if (options.secondEmitter) {
        AddEmitter(data, "B", true, options.secondEmitterColumn, options);
    }
}

// 설정이다(User 기본값 — 상태 둘 Active 0, position User 하나, 생성 수·묶음 0).
struct HandSettings {
    explicit HandSettings(const PlumeCompiledSystemData& data, bool determinism = true) noexcept {
        users[0] = {"User.State", PlumeTypes::Int,
                    Span<const uint8>(reinterpret_cast<const uint8*>(&state), sizeof(state))};
        users[1] = {"User.EmitterState", PlumeTypes::Int,
                    Span<const uint8>(reinterpret_cast<const uint8*>(&state), sizeof(state))};
        users[2] = {"User.Where", PlumeTypes::Position,
                    Span<const uint8>(reinterpret_cast<const uint8*>(&where), sizeof(where))};
        users[3] = {"User.SpawnCount", PlumeTypes::Int,
                    Span<const uint8>(reinterpret_cast<const uint8*>(&state), sizeof(state))};
        users[4] = {"User.SpawnGroup", PlumeTypes::Int,
                    Span<const uint8>(reinterpret_cast<const uint8*>(&state), sizeof(state))};
        settings.compiled = &data;
        settings.determinism = determinism;
        settings.randomSeed = SystemSeed;
        settings.userParameters = Span<const PlumeSimUserParameter>(users);
        settings.emitters = Span<const PlumeEmitterSimSettings>(emitters, data.emitters.Size());
    }

    int32 state = 0;
    Vec3d where = Vec3d(1.0e7, -2.5, 3.25);
    PlumeSimUserParameter users[5];
    PlumeEmitterSimSettings emitters[2];
    PlumeSystemSimSettings settings;
};

inline UniquePtr<PlumeSystemBatch> MakeBatch(const PlumeSystemSimSettings& settings) noexcept {
    auto batch = PlumeSystemBatch::Create(settings);
    Need(static_cast<bool>(batch), "Plume hand test batch was not created");
    return Move(batch.Value());
}

inline PlumeSystemInstance* Add(PlumeSystemBatch& batch, RandomStream& stream,
                                int32 offset) noexcept {
    PlumeInstanceSimSettings settings;
    settings.randomSeedOffset = offset;
    auto instance = batch.AddInstance(settings, stream);
    Need(static_cast<bool>(instance), "Plume hand test instance was not added");
    return instance.Value();
}

// 묶음 한 프레임이다(최대 dt clamp는 끈다 — dt를 그대로 쓰는 시험이 있다, 8.20.2절).
inline void Tick(PlumeSystemBatch& batch, float deltaTime, float& time) noexcept {
    time += deltaTime;
    PlumeBatchTickArgs args;
    args.limitDeltaTime = false;
    args.worldDeltaTime = deltaTime;
    args.deltaTime = deltaTime;
    args.time = time;
    args.realTime = time;
    Need(static_cast<bool>(batch.Tick(args)), "Plume hand test tick failed");
}

inline int32 IntAt(const PlumeSystemBatch& batch, uint16 component, usize row) noexcept {
    return batch.InstanceData().CurrentData()->Int32Component(component)[row];
}

inline uint32 Bits(float value) noexcept {
    return platform::BitCast<uint32>(value);
}

inline uint32 FloatBitsAt(const PlumeSystemBatch& batch, uint16 component, usize row) noexcept {
    return Bits(batch.InstanceData().CurrentData()->FloatComponent(component)[row]);
}

// 행 row가 기대 값인가(태그 = 시드 + offset, tick·인스턴스 수·프레임 수, 나이·dt bit).
inline bool RowIs(const PlumeSystemBatch& batch, usize row, int32 tag, int32 tick, int32 count,
                  int32 frames, float age, float delta) noexcept {
    return IntAt(batch, TagInt, row) == tag && IntAt(batch, TickInt, row) == tick &&
           IntAt(batch, CountInt, row) == count && IntAt(batch, FramesInt, row) == frames &&
           FloatBitsAt(batch, AgeFloat, row) == Bits(age) &&
           FloatBitsAt(batch, DtFloat, row) == Bits(delta);
}

// 경고 템플릿을 세는 로그 sink다.
class BatchLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 64;
    static constexpr usize TextBytes = 256;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (count < MaxRecords) {
            levels[count] = event.level;
            const usize bytes = event.messageTemplate.ByteCount() < TextBytes - 1
                                    ? event.messageTemplate.ByteCount()
                                    : TextBytes - 1;
            memcpy(templates[count], event.messageTemplate.Data(), bytes);
            templates[count][bytes] = 0;
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 Count(LogLevel level, const char* text) const noexcept {
        uint32 matches = 0;
        for (uint32 index = 0; index < count; ++index) {
            if (levels[index] == level && strcmp(templates[index], text) == 0) {
                ++matches;
            }
        }

        return matches;
    }

    // level 이상(Warning이면 Warning·Error·Fatal)의 기록 수다.
    uint32 CountAtLeast(LogLevel level) const noexcept {
        uint32 matches = 0;
        for (uint32 index = 0; index < count; ++index) {
            if (levels[index] >= level) {
                ++matches;
            }
        }

        return matches;
    }

    // level 이상 기록 가운데 앞의 skip개를 건너뛴 나머지 글(template)을 stderr에 찍는다(시험이
    // 기대와 다를 때 원인 진단용).
    void PrintAtLeast(LogLevel level, uint32 skip) const noexcept {
        uint32 seen = 0;
        for (uint32 index = 0; index < count; ++index) {
            if (levels[index] >= level && seen++ >= skip) {
                fprintf(stderr, "  log %u \"%s\"\n", static_cast<uint32>(levels[index]),
                        templates[index]);
            }
        }
    }

    LogLevel levels[MaxRecords]{};
    char templates[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

// 시험 동안 Manual LogSystem에 capture를 붙여 설치한다(앞 시험이 남긴 알림은 버리는 설치로 비운다).
struct BatchLogs {
    BatchLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count(const char* text) noexcept {
        (void)logs.Pump();
        return capture.Count(LogLevel::Warning, text);
    }

    // 경고 이상 기록 수다(어떤 경고도 없어야 하는 시험).
    uint32 WarningCount() noexcept {
        (void)logs.Pump();
        return capture.CountAtLeast(LogLevel::Warning);
    }

    // 앞의 skip개를 건너뛴 경고 이상 기록을 찍는다(WarningCount가 기대와 다를 때).
    void PrintWarnings(uint32 skip) noexcept {
        (void)logs.Pump();
        capture.PrintAtLeast(LogLevel::Warning, skip);
    }

    SystemAllocator allocator;
    BatchLogCapture capture;
    LogSystem logs;
};

} // namespace rocks::plume_hand_test
