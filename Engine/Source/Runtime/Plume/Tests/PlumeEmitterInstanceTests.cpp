#include <PlumeTestFixtures/PlumeHandSystem.h>

#include <Core/Containers/Array.h>
#include <Core/Math/RandomStream.h>
#include <Plume/ParticleAllocationEstimate.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumeLimits.h>
#include <Plume/PlumeSimulationHost.h>
#include <Plume/PlumeSystemInstance.h>
#include <TestSupport/Test.h>

// PU5b3 이미터 tick 시험이다(Docs/Design/Plume/08-Simulation/08.16-Pu5bSimulationCore.ko.md 8.16.8·
// 8.16.9절). 손으로 조립한 시스템(PlumeHandSystem.h — 시스템 스크립트가 User.SpawnCount·
// User.SpawnGroup을 이미터 A 생성 정보에 옮기고, 입자 생성은 태그·묶음·이미터 나이·난수를 쓰고
// 갱신은 나이를 늘려 수명이 지난 입자를 버린다)으로 생성·갱신 차례, 실행 상태, 할당 모드·추정·
// 상한, 영속 ID, 실행 실패 Disabled, 입자 스크립트 계약, 호스트·결정성을 본다. 실제 모듈 사슬과의
// bit 비교는 PlumeCook 시험(PlumeSimulationHostTests.cpp)이다.
namespace plume_emitter_instance_tests_file {

using namespace rocks;
using namespace plume_hand_test;

// 수명 = 2.5프레임이다: 생긴 뒤 세 번째 갱신(나이 3프레임)에서 버려져 세 세대가 남는다.
constexpr float ShortLifetime = 2.5f * FrameDelta;
constexpr int32 LiveGenerations = 3;
constexpr int32 SpawnPerFrame = 3;
constexpr int32 SpawnGroupValue = 5;
constexpr int32 SteadyFrames = 5;
constexpr int32 FixedCapacity = 4;
constexpr int32 OtherReporter = 12345;
constexpr int32 OtherReport = 50;
constexpr int32 BulkSpawn = 40;
constexpr int32 BulkFrames = 12;
constexpr uint32 SmallChunkRows = 8;

void SetSpawn(PlumeSystemInstance& instance, int32 count, int32 group = SpawnGroupValue) noexcept {
    Need(static_cast<bool>(instance.Users().SetInt("User.SpawnCount", count)), "spawn count");
    Need(static_cast<bool>(instance.Users().SetInt("User.SpawnGroup", group)), "spawn group");
}

void SetEmitterState(PlumeSystemInstance& instance, PlumeExecutionState state) noexcept {
    Need(static_cast<bool>(instance.Users().SetInt("User.EmitterState", static_cast<int32>(state))),
         "emitter state");
}

const ParticleBuffer& Live(const PlumeSystemInstance& instance, usize emitter = 0) noexcept {
    const ParticleBuffer* current = instance.Emitter(emitter).Particles().CurrentData();
    Need(current != nullptr, "Plume emitter test has no particle buffer");
    return *current;
}

int32 TagOf(const PlumeSystemInstance& instance, int32 row) noexcept {
    return Live(instance).Int32Component(ParticleTagInt)[row];
}

int32 GroupOf(const PlumeSystemInstance& instance, int32 row) noexcept {
    return Live(instance).Int32Component(ParticleGroupInt)[row];
}

uint32 AgeBitsOf(const PlumeSystemInstance& instance, int32 row) noexcept {
    return Bits(Live(instance).FloatComponent(ParticleAgeFloat)[row]);
}

uint32 EmitterAgeBitsOf(const PlumeSystemInstance& instance, int32 row) noexcept {
    return Bits(Live(instance).FloatComponent(ParticleEmitterAgeFloat)[row]);
}

float NoiseOf(const PlumeSystemInstance& instance, int32 row) noexcept {
    return Live(instance).FloatComponent(ParticleNoiseFloat)[row];
}

// dt를 count번 더한 float 값이다(이미터·입자 나이와 같은 차례로 더한다).
float Accumulated(int32 count) noexcept {
    float value = 0.0f;
    for (int32 step = 0; step < count; ++step) {
        value += FrameDelta;
    }

    return value;
}

HandOptions SpawningOptions() noexcept {
    HandOptions options;
    options.spawnInfo = true;
    options.lifetime = ShortLifetime;
    return options;
}

// 입자 열 bit를 모두 늘어놓는다(결정성 비교).
void Snapshot(const PlumeSystemInstance& instance, Array<uint32>& out) noexcept {
    const ParticleBuffer& live = Live(instance);
    const int32 rows = live.InstanceCount();
    Need(static_cast<bool>(out.TryPushBack(static_cast<uint32>(rows))), "snapshot");
    for (uint16 component = 0; component < ParticleFloats; ++component) {
        for (int32 row = 0; row < rows; ++row) {
            Need(static_cast<bool>(out.TryPushBack(Bits(live.FloatComponent(component)[row]))),
                 "snapshot");
        }
    }

    for (uint16 component = 0; component < ParticleInts; ++component) {
        for (int32 row = 0; row < rows; ++row) {
            Need(static_cast<bool>(
                     out.TryPushBack(static_cast<uint32>(live.Int32Component(component)[row]))),
                 "snapshot");
        }
    }
}

bool SameBits(const Array<uint32>& left, const Array<uint32>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// 호스트로 bulk 생성을 BulkFrames번 돌린 입자 열이다(VM 실행 설정만 바꾼다).
void RunHost(const PlumeVmExecuteOptions& vmOptions, Array<uint32>& out) noexcept {
    PlumeCompiledSystemData data;
    HandOptions options;
    options.spawnInfo = true;
    MakeSystem(data, options);
    HandSettings hand(data, false);
    PlumeSimulationHostSettings hostSettings;
    hostSettings.seed = HostSeed;
    hostSettings.vmOptions = vmOptions;
    PlumeSimulationHost host(hostSettings);
    auto batch = host.AddSystem(hand.settings);
    Need(static_cast<bool>(batch), "host system");
    auto instance = batch.Value()->AddInstance(PlumeInstanceSimSettings{});
    Need(static_cast<bool>(instance), "host instance");
    SetSpawn(*instance.Value(), BulkSpawn);
    for (int32 frame = 0; frame < BulkFrames; ++frame) {
        Need(static_cast<bool>(host.Tick(FrameDelta)), "host tick");
    }

    Snapshot(*instance.Value(), out);
}

// 생성·갱신 차례: 첫 tick은 생성만(새 입자는 그 프레임 갱신을 건너뛴다), 다음 tick은 남은 입자
// 갱신 뒤 생성(앞 행 = 남은 입자). 태그 = 생성 누계 + 행, 묶음 = Emitter.SpawnGroup, 이미터 나이
// probe = tick 뒤 Emitter.Age. 수명이 지나면 버려져 세 세대가 남는다.
TEST(Plume_EmitterSpawnAndUpdate) {
    PlumeCompiledSystemData data;
    MakeSystem(data, SpawningOptions());
    HandSettings hand(data);
    auto batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    SetSpawn(*instance, SpawnPerFrame);
    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    const PlumeEmitterInstance& emitter = instance->Emitter(0);
    REQUIRE(emitter.NumParticles() == SpawnPerFrame);
    CHECK(emitter.TickCount() == 1u);
    CHECK(emitter.ExecutionState() == PlumeExecutionState::Active);
    CHECK(emitter.Frame().totalSpawnedParticles == SpawnPerFrame);
    CHECK(emitter.Frame().numParticles == SpawnPerFrame);
    CHECK(Bits(emitter.Frame().age) == Bits(Accumulated(1)));
    for (int32 row = 0; row < SpawnPerFrame; ++row) {
        CHECK(TagOf(*instance, row) == row);
        CHECK(GroupOf(*instance, row) == SpawnGroupValue);
        CHECK(AgeBitsOf(*instance, row) == Bits(0.0f));
        CHECK(EmitterAgeBitsOf(*instance, row) == Bits(Accumulated(1)));
        CHECK(NoiseOf(*instance, row) >= 0.0f);
        CHECK(NoiseOf(*instance, row) < 1.0f);
    }

    Tick(*batch, FrameDelta, time);
    REQUIRE(emitter.NumParticles() == 2 * SpawnPerFrame);
    CHECK(emitter.TickCount() == 2u);
    CHECK(emitter.Frame().totalSpawnedParticles == 2 * SpawnPerFrame);
    for (int32 row = 0; row < SpawnPerFrame; ++row) {
        CHECK(TagOf(*instance, row) == row);
        CHECK(AgeBitsOf(*instance, row) == Bits(0.0f + FrameDelta));
        CHECK(EmitterAgeBitsOf(*instance, row) == Bits(Accumulated(1)));
        const int32 fresh = SpawnPerFrame + row;
        CHECK(TagOf(*instance, fresh) == fresh);
        CHECK(AgeBitsOf(*instance, fresh) == Bits(0.0f));
        CHECK(EmitterAgeBitsOf(*instance, fresh) == Bits(Accumulated(2)));
    }

    for (int32 frame = 2; frame < SteadyFrames; ++frame) {
        Tick(*batch, FrameDelta, time);
    }

    REQUIRE(emitter.NumParticles() == LiveGenerations * SpawnPerFrame);
    CHECK(emitter.Frame().totalSpawnedParticles == SteadyFrames * SpawnPerFrame);
    const int32 firstAlive = (SteadyFrames - LiveGenerations) * SpawnPerFrame;
    for (int32 row = 0; row < emitter.NumParticles(); ++row) {
        CHECK(TagOf(*instance, row) == firstAlive + row);
    }

    CHECK(batch->Running(0)->Frame().emitters[0].numParticles == emitter.NumParticles());
}

// 묶음 값: 생성 정보 Emitter.SpawnGroup이 입자에 간다. count ≤ 0이면 만들지 않는다.
TEST(Plume_EmitterSpawnGroupAndZeroCount) {
    PlumeCompiledSystemData data;
    MakeSystem(data, SpawningOptions());
    HandSettings hand(data);
    auto batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    SetSpawn(*instance, 0, 9);
    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    CHECK(instance->Emitter(0).NumParticles() == 0);
    CHECK(instance->Emitter(0).Frame().totalSpawnedParticles == 0);
    SetSpawn(*instance, -4, 9);
    Tick(*batch, FrameDelta, time);
    CHECK(instance->Emitter(0).NumParticles() == 0);
    SetSpawn(*instance, 2, 9);
    Tick(*batch, FrameDelta, time);
    REQUIRE(instance->Emitter(0).NumParticles() == 2);
    CHECK(GroupOf(*instance, 0) == 9);
    CHECK(GroupOf(*instance, 1) == 9);
}

// Inactive: 생성 정보가 남아도 새 입자를 만들지 않고 남은 입자는 끝까지 간다(갱신은 돈다).
// 모두 사라지면 tick은 버퍼를 비우고 끝난다. InactiveClear: 남은 입자를 지우고 Inactive가 된다.
TEST(Plume_EmitterInactiveStates) {
    PlumeCompiledSystemData data;
    MakeSystem(data, SpawningOptions());
    HandSettings hand(data);
    auto batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    SetSpawn(*instance, SpawnPerFrame);
    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    Tick(*batch, FrameDelta, time);
    const PlumeEmitterInstance& emitter = instance->Emitter(0);
    REQUIRE(emitter.NumParticles() == 2 * SpawnPerFrame);
    SetEmitterState(*instance, PlumeExecutionState::Inactive);
    Tick(*batch, FrameDelta, time);
    CHECK(emitter.ExecutionState() == PlumeExecutionState::Inactive);
    REQUIRE(emitter.NumParticles() == 2 * SpawnPerFrame);
    CHECK(emitter.Frame().totalSpawnedParticles == 2 * SpawnPerFrame);
    CHECK(AgeBitsOf(*instance, 0) == Bits(0.0f + FrameDelta + FrameDelta));
    // 첫 세대는 다음 tick(나이 3프레임)에, 둘째 세대는 그다음 tick에 사라진다.
    Tick(*batch, FrameDelta, time);
    CHECK(emitter.NumParticles() == SpawnPerFrame);
    Tick(*batch, FrameDelta, time);
    CHECK(emitter.NumParticles() == 0);
    const uint32 ticks = emitter.TickCount();
    Tick(*batch, FrameDelta, time);
    CHECK(emitter.NumParticles() == 0);
    CHECK(emitter.ExecutionState() == PlumeExecutionState::Inactive);
    // Inactive이고 입자가 없으면 tick하지 않는다(UE ShouldTick).
    CHECK(emitter.TickCount() == ticks);

    SetEmitterState(*instance, PlumeExecutionState::Active);
    Tick(*batch, FrameDelta, time);
    REQUIRE(emitter.NumParticles() == SpawnPerFrame);
    Tick(*batch, FrameDelta, time);
    REQUIRE(emitter.NumParticles() == 2 * SpawnPerFrame);
    SetEmitterState(*instance, PlumeExecutionState::InactiveClear);
    Tick(*batch, FrameDelta, time);
    CHECK(emitter.NumParticles() == 0);
    CHECK(emitter.Frame().numParticles == 0);
    CHECK(emitter.ExecutionState() == PlumeExecutionState::Inactive);
    // 인스턴스 쪽 이미터 원소는 tick 시작(시스템 스크립트 전)에 모으므로 지운 결과는 다음 tick에
    // 보인다(UE Engine.Emitter.NumParticles도 지난 프레임 수).
    CHECK(batch->Running(0)->Frame().emitters[0].numParticles == 2 * SpawnPerFrame);
    Tick(*batch, FrameDelta, time);
    CHECK(batch->Running(0)->Frame().emitters[0].numParticles == 0);
}

// 두 인스턴스는 각자 InstanceSeed로 다른 난수를 쓴다. 생성 누계는 인스턴스마다다.
TEST(Plume_EmitterInstancesAreIndependent) {
    PlumeCompiledSystemData data;
    MakeSystem(data, SpawningOptions());
    HandSettings hand(data, false);
    auto batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* first = Add(*batch, stream, 0);
    PlumeSystemInstance* second = Add(*batch, stream, 0);
    SetSpawn(*first, SpawnPerFrame);
    SetSpawn(*second, 1);
    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    Tick(*batch, FrameDelta, time);
    REQUIRE(first->Emitter(0).NumParticles() == 2 * SpawnPerFrame);
    REQUIRE(second->Emitter(0).NumParticles() == 2);
    CHECK(first->Emitter(0).Frame().totalSpawnedParticles == 2 * SpawnPerFrame);
    CHECK(second->Emitter(0).Frame().totalSpawnedParticles == 2);
    CHECK(TagOf(*second, 1) == 1);
    CHECK(Bits(NoiseOf(*first, 0)) != Bits(NoiseOf(*second, 0)));
    // 같은 인스턴스 안에서도 행마다 다르다.
    CHECK(Bits(NoiseOf(*first, 0)) != Bits(NoiseOf(*first, 1)));
}

// AutomaticEstimate: 최대 할당이 커질 때 보고하고, 인스턴스를 지우면 그 기록을 잊는다.
TEST(Plume_EmitterAllocationEstimate) {
    PlumeCompiledSystemData data;
    MakeSystem(data, SpawningOptions());
    HandSettings hand(data);
    ParticleAllocationEstimate estimate;
    hand.emitters[0].estimate = &estimate;
    auto batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* first = Add(*batch, stream, 0);
    PlumeSystemInstance* second = Add(*batch, stream, OffsetStep);
    SetSpawn(*first, SpawnPerFrame);
    SetSpawn(*second, SpawnPerFrame);
    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    CHECK(estimate.ReportCount() == 2);
    CHECK(estimate.Estimate() == SpawnPerFrame);
    Tick(*batch, FrameDelta, time);
    CHECK(estimate.ReportCount() == 2);
    CHECK(estimate.Estimate() == 2 * SpawnPerFrame);
    REQUIRE(static_cast<bool>(batch->RemoveInstance(second)));
    CHECK(estimate.ReportCount() == 1);
    batch.Reset();
    CHECK(estimate.ReportCount() == 0);
}

// FixedCount: 버퍼는 늘 preAllocationCount이고 넘는 생성은 버린다(생성 누계는 만든 수만큼).
// 추정에 보고하지 않는다.
TEST(Plume_EmitterFixedCountDropsSpawns) {
    PlumeCompiledSystemData data;
    MakeSystem(data, SpawningOptions());
    HandSettings hand(data);
    ParticleAllocationEstimate estimate;
    hand.emitters[0].allocation = ParticleAllocationMode::FixedCount;
    hand.emitters[0].preAllocationCount = FixedCapacity;
    hand.emitters[0].estimate = &estimate;
    auto batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    SetSpawn(*instance, SpawnPerFrame);
    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    CHECK(instance->Emitter(0).NumParticles() == SpawnPerFrame);
    Tick(*batch, FrameDelta, time);
    REQUIRE(instance->Emitter(0).NumParticles() == FixedCapacity);
    CHECK(instance->Emitter(0).Frame().totalSpawnedParticles == FixedCapacity);
    CHECK(TagOf(*instance, FixedCapacity - 1) == FixedCapacity - 1);
    Tick(*batch, FrameDelta, time);
    CHECK(instance->Emitter(0).NumParticles() == FixedCapacity);
    CHECK(instance->Emitter(0).Frame().totalSpawnedParticles == FixedCapacity);
    CHECK(estimate.ReportCount() == 0);
}

// FixedCount의 큰 burst는 전역 상한에 걸리지 않고 남은 자리만 채운다(UE MaxInstanceCount =
// preAllocationCount — 상한 판정은 자른 할당으로 한다).
TEST(Plume_EmitterFixedCountBurstStaysUnderLimit) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeCompiledSystemData data;
    MakeSystem(data, SpawningOptions());
    HandSettings hand(data);
    hand.emitters[0].allocation = ParticleAllocationMode::FixedCount;
    hand.emitters[0].preAllocationCount = FixedCapacity;
    auto batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    SetSpawn(*instance, PlumeMaxCpuParticlesPerEmitter + 1);
    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    CHECK(instance->Emitter(0).NumParticles() == FixedCapacity);
    CHECK(instance->Emitter(0).Frame().totalSpawnedParticles == FixedCapacity);
    CHECK(logs.Count(LimitTemplate) == 0);
}

// 생성 정보 [음수, 양수]: 음수는 건너뛰고 남은 자리를 늘리지 않는다(UE는 늘려 할당을 넘을 수
// 있다 — 8.16.8절). 양수 생성 정보는 남은 자리만큼만 만든다.
TEST(Plume_EmitterNegativeSpawnInfoKeepsRoom) {
    PlumeCompiledSystemData data;
    HandOptions options = SpawningOptions();
    options.mirroredSpawnInfo = true;
    MakeSystem(data, options);
    HandSettings hand(data);
    hand.emitters[0].allocation = ParticleAllocationMode::FixedCount;
    hand.emitters[0].preAllocationCount = FixedCapacity;
    auto batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    SetSpawn(*instance, -(FixedCapacity + SpawnPerFrame));
    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    CHECK(instance->Emitter(0).NumParticles() == FixedCapacity);
    CHECK(instance->Emitter(0).Frame().totalSpawnedParticles == FixedCapacity);
    CHECK(GroupOf(*instance, 0) == SpawnGroupValue);
}

// 전역 상한을 넘는 요청: 그 프레임 생성을 모두 버리고, 추정 기록을 모두 지우며, 경고는 이미터
// 인스턴스마다 한 번이다. 남은 입자는 그대로 간다.
TEST(Plume_EmitterParticleLimit) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeCompiledSystemData data;
    MakeSystem(data, SpawningOptions());
    HandSettings hand(data);
    ParticleAllocationEstimate estimate;
    (void)estimate.Report(OtherReporter, OtherReport);
    hand.emitters[0].estimate = &estimate;
    auto batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    SetSpawn(*instance, SpawnPerFrame);
    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    REQUIRE(instance->Emitter(0).NumParticles() == SpawnPerFrame);
    SetSpawn(*instance, PlumeMaxCpuParticlesPerEmitter);
    Tick(*batch, FrameDelta, time);
    CHECK(instance->Emitter(0).NumParticles() == SpawnPerFrame);
    CHECK(instance->Emitter(0).Frame().totalSpawnedParticles == SpawnPerFrame);
    CHECK(estimate.ReportCount() == 0);
    CHECK(logs.Count(LimitTemplate) == 1);
    Tick(*batch, FrameDelta, time);
    CHECK(logs.Count(LimitTemplate) == 1);
    CHECK(instance->Emitter(0).ExecutionState() == PlumeExecutionState::Active);
    CHECK(instance->Emitter(0).Frame().totalSpawnedParticles == SpawnPerFrame);
    SetSpawn(*instance, 1);
    Tick(*batch, FrameDelta, time);
    CHECK(instance->Emitter(0).Frame().totalSpawnedParticles == SpawnPerFrame + 1);
}

// 영속 ID: 생성이 ID를 얻고(태그 = 이미터 tick 수) 버려진 ID는 다음 생성이 다시 쓴다.
TEST(Plume_EmitterPersistentIds) {
    PlumeCompiledSystemData data;
    HandOptions options = SpawningOptions();
    options.persistentIds = true;
    MakeSystem(data, options);
    HandSettings hand(data);
    auto batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    SetSpawn(*instance, SpawnPerFrame);
    float time = 0.0f;
    for (int32 frame = 0; frame < LiveGenerations; ++frame) {
        Tick(*batch, FrameDelta, time);
    }

    const ParticleSet& particles = instance->Emitter(0).Particles();
    CHECK(particles.MaxUsedId() == LiveGenerations * SpawnPerFrame - 1);
    for (int32 row = 0; row < LiveGenerations * SpawnPerFrame; ++row) {
        CHECK(Live(*instance).Int32Component(ParticleIdInt)[row] == row);
        CHECK(Live(*instance).Int32Component(ParticleIdInt + 1)[row] == row / SpawnPerFrame + 1);
    }

    Tick(*batch, FrameDelta, time);
    REQUIRE(instance->Emitter(0).NumParticles() == LiveGenerations * SpawnPerFrame);
    CHECK(particles.MaxUsedId() == LiveGenerations * SpawnPerFrame - 1);
    bool seen[SpawnPerFrame] = {};
    const int32 freshRow = (LiveGenerations - 1) * SpawnPerFrame;
    for (int32 row = freshRow; row < freshRow + SpawnPerFrame; ++row) {
        const int32 id = Live(*instance).Int32Component(ParticleIdInt)[row];
        REQUIRE(id >= 0);
        REQUIRE(id < SpawnPerFrame);
        CHECK(!seen[id]);
        seen[id] = true;
        CHECK(Live(*instance).Int32Component(ParticleIdInt + 1)[row] == LiveGenerations + 1);
    }
}

// 입자 스크립트 실행 실패(영속 ID 갱신이 열린 채 ID 표 밖 ID): 그 이미터만 Disabled(입자·ID 표
// 지움, 경고 한 번)이고 묶음·다른 이미터는 계속 돈다. 이미터 B는 A와 같은 실행 상태 열(Active)을
// 읽고, 생성 정보가 없어 입자가 없으니 같은 잘못된 갱신 스크립트를 돌지 않는다.
TEST(Plume_EmitterExecutionFailureDisablesEmitter) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeCompiledSystemData data;
    HandOptions options = SpawningOptions();
    options.particleFault = ParticleFault::UpdateBadId;
    options.persistentIds = true;
    options.secondEmitter = true;
    options.secondEmitterColumn = EmitterStateVariable;
    MakeSystem(data, options);
    HandSettings hand(data);
    auto batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    SetSpawn(*instance, SpawnPerFrame);
    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    REQUIRE(instance->Emitter(0).NumParticles() == SpawnPerFrame);
    Tick(*batch, FrameDelta, time);
    CHECK(instance->Emitter(0).ExecutionState() == PlumeExecutionState::Disabled);
    CHECK(instance->Emitter(0).NumParticles() == 0);
    CHECK(logs.Count(EmitterFailedTemplate) == 1);
    CHECK(!batch->IsDisabled());
    CHECK(instance->ActualExecutionState() == PlumeExecutionState::Active);
    CHECK(instance->Emitter(1).ExecutionState() == PlumeExecutionState::Active);
    CHECK(instance->Emitter(0).Particles().MaxUsedId() == -1);
    CHECK(instance->Emitter(0).Particles().IdTableSize() == 0);
    const uint32 ticks = instance->Emitter(0).TickCount();
    const uint32 otherTicks = instance->Emitter(1).TickCount();
    Tick(*batch, FrameDelta, time);
    CHECK(logs.Count(EmitterFailedTemplate) == 1);
    CHECK(instance->Emitter(0).TickCount() == ticks);
    CHECK(instance->Emitter(1).TickCount() == otherTicks + 1);
    CHECK(batch->Running(0)->Frame().emitters[0].numParticles == 0);
}

// 입자 스크립트 계약: 생성이 입력 행을 읽으면·갱신 입력 열 수가 다르면·매개변수 열이 있으면·
// 열을 다 쓰지 않으면·ID 명령이 layout과 어긋나면·외부 함수 선언이 컴파일 결과 externals와
// 어긋나면(PU8d1 결합 대조) CorruptData. 꺼진
// 이미터의 스크립트는 읽지 않는다.
TEST(Plume_EmitterScriptContract) {
    const struct {
        ParticleFault fault;
        bool persistentIds;
        ErrorCode error;
    } cases[] = {{ParticleFault::SpawnReadsInput, false, ErrorCode::CorruptData},
                 {ParticleFault::UpdateBadInputs, false, ErrorCode::CorruptData},
                 {ParticleFault::UpdateParameters, false, ErrorCode::CorruptData},
                 {ParticleFault::UpdateSkipsColumn, false, ErrorCode::CorruptData},
                 {ParticleFault::UpdateWithoutId, true, ErrorCode::CorruptData},
                 {ParticleFault::UpdateStrayId, false, ErrorCode::CorruptData},
                 {ParticleFault::UpdateExternal, false, ErrorCode::CorruptData}};
    for (const auto& item : cases) {
        PlumeCompiledSystemData data;
        HandOptions options = SpawningOptions();
        options.particleFault = item.fault;
        options.persistentIds = item.persistentIds;
        MakeSystem(data, options);
        HandSettings hand(data);
        auto batch = PlumeSystemBatch::Create(hand.settings);
        REQUIRE(!batch);
        CHECK(batch.Error() == item.error);

        hand.emitters[0].simTarget = PlumeSimTarget::Gpu;
        data.emitters[0].hasGpuKernel = true;
        BatchLogs logs;
        LogInstallScope installed(logs.logs);
        auto skipped = PlumeSystemBatch::Create(hand.settings);
        CHECK(static_cast<bool>(skipped));
    }

    PlumeCompiledSystemData data;
    MakeSystem(data, SpawningOptions());
    data.emitters[0].particleSpawn.stats.uniformCount = 2;
    HandSettings hand(data);
    auto wrongUniforms = PlumeSystemBatch::Create(hand.settings);
    REQUIRE(!wrongUniforms);
    CHECK(wrongUniforms.Error() == ErrorCode::CorruptData);
}

// 생성이 행을 버리면 남은 수는 보고 값이고 생성 누계는 실행 행 수만큼 는다(UE Num).
TEST(Plume_EmitterSpawnDropsRows) {
    PlumeCompiledSystemData data;
    HandOptions options = SpawningOptions();
    options.particleFault = ParticleFault::SpawnDropsHalf;
    MakeSystem(data, options);
    HandSettings hand(data);
    auto batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    SetSpawn(*instance, SpawnPerFrame);
    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    REQUIRE(instance->Emitter(0).NumParticles() == 2);
    CHECK(TagOf(*instance, 0) == 0);
    CHECK(TagOf(*instance, 1) == 2);
    CHECK(instance->Emitter(0).Frame().totalSpawnedParticles == SpawnPerFrame);
    Tick(*batch, FrameDelta, time);
    REQUIRE(instance->Emitter(0).NumParticles() == 4);
    CHECK(TagOf(*instance, 2) == SpawnPerFrame);
    CHECK(TagOf(*instance, 3) == SpawnPerFrame + 2);
}

// 호스트: 같은 seed면 bit가 같고, VM chunk 크기·폭을 바꿔도 같다.
TEST(Plume_SimulationHostDeterminism) {
    Array<uint32> reference(TestAllocator());
    RunHost(PlumeVmExecuteOptions{}, reference);
    REQUIRE(reference.Size() > 1);
    REQUIRE(reference[0] > BulkSpawn);
    Array<uint32> again(TestAllocator());
    RunHost(PlumeVmExecuteOptions{}, again);
    CHECK(SameBits(reference, again));
    PlumeVmExecuteOptions small;
    small.chunkRows = SmallChunkRows;
    Array<uint32> chunked(TestAllocator());
    RunHost(small, chunked);
    CHECK(SameBits(reference, chunked));
    PlumeVmExecuteOptions scalar;
    scalar.width = PlumeVmWidth::Scalar;
    Array<uint32> narrow(TestAllocator());
    RunHost(scalar, narrow);
    CHECK(SameBits(reference, narrow));
}

// 호스트 계약: dt 음수·NaN·무한은 InvalidArgument이고 시간을 바꾸지 않는다. 다른 호스트·null
// 묶음 지우기는 NotFound. 호스트 없는 묶음의 인자 하나 AddInstance는 WrongContext.
TEST(Plume_SimulationHostContract) {
    PlumeCompiledSystemData data;
    MakeSystem(data, SpawningOptions());
    HandSettings hand(data);
    PlumeSimulationHost host;
    PlumeSimulationHost other;
    auto batch = host.AddSystem(hand.settings);
    REQUIRE(static_cast<bool>(batch));
    CHECK(host.SystemCount() == 1);
    CHECK(host.System(0) == batch.Value());
    REQUIRE(static_cast<bool>(host.Tick(FrameDelta)));
    const float time = host.Time();
    CHECK(Bits(time) == Bits(FrameDelta));
    CHECK(Bits(host.RealTime()) == Bits(FrameDelta));
    const uint32 badDeltas[] = {Bits(-FrameDelta), QuietNaNBits, InfinityBits};
    for (const uint32 bits : badDeltas) {
        auto ticked = host.Tick(platform::BitCast<float>(bits));
        REQUIRE(!ticked);
        CHECK(ticked.Error() == ErrorCode::InvalidArgument);
    }

    CHECK(Bits(host.Time()) == Bits(time));
    auto missing = other.RemoveSystem(batch.Value());
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);
    auto null = host.RemoveSystem(nullptr);
    REQUIRE(!null);
    CHECK(null.Error() == ErrorCode::NotFound);
    REQUIRE(static_cast<bool>(host.RemoveSystem(batch.Value())));
    CHECK(host.SystemCount() == 0);

    auto loose = MakeBatch(hand.settings);
    auto added = loose->AddInstance(PlumeInstanceSimSettings{});
    REQUIRE(!added);
    CHECK(added.Error() == ErrorCode::WrongContext);
}

} // namespace plume_emitter_instance_tests_file
