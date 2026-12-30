#include <PlumeTestFixtures/PlumeHandSystem.h>

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Transform.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/ParticleSet.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumeResetMode.h>
#include <Plume/PlumeSimSeeds.h>
#include <Plume/PlumeSimulationHost.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>
#include <TestSupport/Test.h>

// PU5c1 인스턴스 수명 조작 시험이다(Docs/Design/Plume/08-Simulation/
// 08.17-Pu5cInstanceStateMachine.ko.md 8.17.9절). 손으로 조립한 시스템(PlumeHandSystem.h — 시스템
// 실행 상태 = User.State, 이미터 A 실행 상태 = User.EmitterState, 생성 수 = User.SpawnCount)으로
// 상태 전이, 재설정 모드, Disabled 요청, 활성 차례·시드, 완료 알림 대기열과 알림 안 API, 묶음
// Disabled 때 API, 호스트 재진입을 본다. 실제 모듈 사슬의 자연 비활성은 PlumeCook 시험이다.
namespace plume_instance_lifecycle_tests_file {

using namespace rocks;
using namespace plume_hand_test;

constexpr int32 SpawnPerFrame = 3;
constexpr int32 WarmFrames = 3;
constexpr int32 MaxRecords = 16;
constexpr int32 FourInstances = 4;
constexpr double MovedX = 125.0;
// 시스템 실행 상태 변수 번호다(이미터 B가 시스템 상태를 따르게 한다).
constexpr int32 SystemStateVariable = 0;
constexpr const char* NoInstanceBufferTemplate =
    "System batch could not prepare empty instance rows ({Error}); it keeps no instance buffer";

// 완료 알림 기록이다(처리기가 가리킨다 — 알린 차례·external).
struct Record {
    int32 count = 0;
    PlumeSystemInstance* order[MaxRecords] = {};
    bool external[MaxRecords] = {};
};

void Note(Record& record, PlumeSystemInstance& instance, bool external) noexcept {
    Need(record.count < MaxRecords, "Plume lifecycle test record is full");
    record.order[record.count] = &instance;
    record.external[record.count] = external;
    ++record.count;
}

int32 CountOf(const Record& record, const PlumeSystemInstance* instance) noexcept {
    int32 count = 0;
    for (int32 index = 0; index < record.count; ++index) {
        count += record.order[index] == instance ? 1 : 0;
    }

    return count;
}

PlumeCompletionHandler Recording(Record& record) noexcept {
    return PlumeCompletionHandler::CreateLambda(
        [&record](PlumeSystemInstance& instance, bool external) noexcept {
            Note(record, instance, external);
        });
}

HandOptions SpawningOptions() noexcept {
    HandOptions options;
    options.spawnInfo = true;
    return options;
}

void SetInt(PlumeSystemInstance& instance, StringView name, int32 value) noexcept {
    Need(static_cast<bool>(instance.Users().SetInt(name, value)), "Plume lifecycle user value");
}

void SetState(PlumeSystemInstance& instance, PlumeExecutionState state) noexcept {
    SetInt(instance, "User.State", static_cast<int32>(state));
}

void SetEmitterState(PlumeSystemInstance& instance, PlumeExecutionState state) noexcept {
    SetInt(instance, "User.EmitterState", static_cast<int32>(state));
}

// 상태 전이(8.17.2절): 만들기 → PendingSpawn → Running. Deactivate(false)는 요청 Inactive이고
// 시스템 스크립트에 Engine.Owner.ExecutionState로 보인다. 스크립트가 Complete를 쓰면 None·알림
// (external 거짓) 한 번, 다시 Activate하면 PendingSpawn·나이 0·알림 표시를 다시 켜고
// Deactivate(true)는 곧바로 None·입자 0·알림(참)이다. 끝난 인스턴스의 Deactivate(true)는 없다.
TEST(Plume_InstanceTransitions) {
    PlumeCompiledSystemData data;
    MakeSystem(data, SpawningOptions());
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    Record record;
    instance->SetCompletionHandler(Recording(record));
    CHECK(instance->State() == PlumeSystemInstanceState::PendingSpawn);
    CHECK(instance->ActualExecutionState() == PlumeExecutionState::Active);
    CHECK(instance->RequestedExecutionState() == PlumeExecutionState::Active);
    CHECK(!instance->IsComplete());
    CHECK(batch->PendingCount() == 1);
    SetInt(*instance, "User.SpawnCount", SpawnPerFrame);
    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    CHECK(instance->State() == PlumeSystemInstanceState::Running);
    CHECK(instance->Frame().ownerExecutionState == PlumeExecutionState::Active);

    instance->Deactivate(false);
    CHECK(instance->RequestedExecutionState() == PlumeExecutionState::Inactive);
    CHECK(instance->State() == PlumeSystemInstanceState::Running);
    Tick(*batch, FrameDelta, time);
    CHECK(instance->Frame().ownerExecutionState == PlumeExecutionState::Inactive);
    CHECK(record.count == 0);

    SetState(*instance, PlumeExecutionState::Complete);
    Tick(*batch, FrameDelta, time);
    CHECK(instance->State() == PlumeSystemInstanceState::None);
    CHECK(instance->ActualExecutionState() == PlumeExecutionState::Complete);
    CHECK(instance->RequestedExecutionState() == PlumeExecutionState::Complete);
    CHECK(instance->IsComplete());
    REQUIRE(record.count == 1);
    CHECK(record.order[0] == instance);
    CHECK(!record.external[0]);
    Tick(*batch, FrameDelta, time);
    CHECK(record.count == 1);

    SetState(*instance, PlumeExecutionState::Active);
    REQUIRE(static_cast<bool>(instance->Activate(PlumeResetMode::ResetAll)));
    CHECK(instance->State() == PlumeSystemInstanceState::PendingSpawn);
    CHECK(instance->Age() == 0.0f);
    CHECK(instance->TickCount() == 0);
    CHECK(instance->RequestedExecutionState() == PlumeExecutionState::Active);
    for (int32 frame = 0; frame < WarmFrames; ++frame) {
        Tick(*batch, FrameDelta, time);
    }

    CHECK(instance->TickCount() == WarmFrames);
    REQUIRE(instance->Emitter(0).NumParticles() > 0);
    instance->Deactivate(true);
    CHECK(instance->State() == PlumeSystemInstanceState::None);
    CHECK(instance->ActualExecutionState() == PlumeExecutionState::Complete);
    CHECK(instance->Emitter(0).ExecutionState() == PlumeExecutionState::Complete);
    CHECK(instance->Emitter(0).NumParticles() == 0);
    CHECK(batch->RunningCount() == 0);
    REQUIRE(record.count == 2);
    CHECK(record.external[1]);
    instance->Deactivate(true);
    CHECK(record.count == 2);
    // 완료 뒤 Deactivate(false)는 요청 규칙만 따른다(Complete → Inactive).
    instance->Deactivate(false);
    CHECK(instance->RequestedExecutionState() == PlumeExecutionState::Inactive);
    CHECK(instance->State() == PlumeSystemInstanceState::None);
}

// 재설정 모드(8.17.4절): ResetAll은 입자·누계 0·나이·tick 0, ResetSystem은 입자·누계를 두고
// 나이·tick만 0, None은 아무것도 하지 않는다. Disabled 이미터는 ResetAll·ResetSystem에 그대로이고
// ReInit만 새로 만든다. 돌 이미터가 없으면 Activate가 곧바로 완료이고 활성된 적 없으니 알리지
// 않는다.
TEST(Plume_InstanceResetModes) {
    PlumeCompiledSystemData data;
    HandOptions options = SpawningOptions();
    options.secondEmitter = true; // 이미터 B는 실행 상태 열이 없어 첫 tick부터 Disabled다
    MakeSystem(data, options);
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    Record record;
    instance->SetCompletionHandler(Recording(record));
    SetInt(*instance, "User.SpawnCount", SpawnPerFrame);
    float time = 0.0f;
    for (int32 frame = 0; frame < WarmFrames; ++frame) {
        Tick(*batch, FrameDelta, time);
    }

    const PlumeEmitterInstance* emitter = &instance->Emitter(0);
    const int32 particles = emitter->NumParticles();
    const int32 spawned = emitter->Frame().totalSpawnedParticles;
    REQUIRE(particles > 0);
    CHECK(instance->Emitter(1).ExecutionState() == PlumeExecutionState::Disabled);

    REQUIRE(static_cast<bool>(instance->Activate(PlumeResetMode::None)));
    CHECK(instance->State() == PlumeSystemInstanceState::Running);
    CHECK(instance->TickCount() == WarmFrames);

    REQUIRE(static_cast<bool>(instance->Activate(PlumeResetMode::ResetSystem)));
    CHECK(&instance->Emitter(0) == emitter);
    CHECK(instance->State() == PlumeSystemInstanceState::PendingSpawn);
    CHECK(instance->Age() == 0.0f);
    CHECK(emitter->NumParticles() == particles);
    CHECK(emitter->Frame().totalSpawnedParticles == spawned);
    CHECK(emitter->Frame().age == 0.0f);
    CHECK(emitter->TickCount() == 0u);
    CHECK(emitter->ExecutionState() == PlumeExecutionState::Active);
    CHECK(instance->Emitter(1).ExecutionState() == PlumeExecutionState::Disabled);
    Tick(*batch, FrameDelta, time);

    REQUIRE(static_cast<bool>(instance->Activate(PlumeResetMode::ResetAll)));
    CHECK(emitter->NumParticles() == 0);
    CHECK(emitter->Frame().totalSpawnedParticles == 0);
    CHECK(emitter->TickCount() == 0u);
    CHECK(instance->Emitter(1).ExecutionState() == PlumeExecutionState::Disabled);
    Tick(*batch, FrameDelta, time);
    CHECK(emitter->NumParticles() == SpawnPerFrame);
    CHECK(emitter->Frame().totalSpawnedParticles == SpawnPerFrame);

    // A도 Disabled면 돌 이미터가 없어 tick이 끝내고(알림 한 번), ResetSystem은 곧바로 완료다(알림
    // 없음 — 알림 표시는 Active로 바뀔 때 켜지는데 앞 완료가 이미 썼고 이번엔 Active가 되지
    // 않았다).
    SetEmitterState(*instance, PlumeExecutionState::Disabled);
    Tick(*batch, FrameDelta, time);
    CHECK(emitter->ExecutionState() == PlumeExecutionState::Disabled);
    CHECK(instance->State() == PlumeSystemInstanceState::None);
    REQUIRE(record.count == 1);
    SetEmitterState(*instance, PlumeExecutionState::Active);
    REQUIRE(static_cast<bool>(instance->Activate(PlumeResetMode::ResetSystem)));
    CHECK(instance->State() == PlumeSystemInstanceState::None);
    CHECK(instance->ActualExecutionState() == PlumeExecutionState::Complete);
    CHECK(emitter->ExecutionState() == PlumeExecutionState::Disabled);
    CHECK(record.count == 1);

    // ReInit은 이미터를 새로 만든다(처음 상태 Active, 입자 없음).
    REQUIRE(static_cast<bool>(instance->Activate(PlumeResetMode::ReInit)));
    CHECK(instance->State() == PlumeSystemInstanceState::PendingSpawn);
    CHECK(instance->Emitter(0).ExecutionState() == PlumeExecutionState::Active);
    CHECK(instance->Emitter(1).ExecutionState() == PlumeExecutionState::Active);
    CHECK(instance->Emitter(0).NumParticles() == 0);
    CHECK(instance->Emitter(0).Frame().totalSpawnedParticles == 0);
    Tick(*batch, FrameDelta, time);
    CHECK(instance->Emitter(0).NumParticles() == SpawnPerFrame);
    CHECK(instance->Emitter(1).ExecutionState() == PlumeExecutionState::Disabled);
}

// Disabled 이미터가 있는 ResetAll(8.17.4절 — UE ResetSimulation): 스크립트가 Disabled로 둔 이미터는
// 입자·생성 누계를 그대로 두고 나이·tick 수만 0, InstanceSeed는 새 값이다. 다른 이미터는
// 재설정된다.
TEST(Plume_InstanceResetAllKeepsDisabledEmitter) {
    PlumeCompiledSystemData data;
    HandOptions options = SpawningOptions();
    options.secondEmitter = true;
    options.secondEmitterColumn = SystemStateVariable; // B는 시스템 상태(Active)를 따른다
    MakeSystem(data, options);
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    SetInt(*instance, "User.SpawnCount", SpawnPerFrame);
    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    Tick(*batch, FrameDelta, time);
    SetEmitterState(*instance, PlumeExecutionState::Disabled);
    Tick(*batch, FrameDelta, time);
    const PlumeEmitterInstance& disabled = instance->Emitter(0);
    REQUIRE(disabled.ExecutionState() == PlumeExecutionState::Disabled);
    REQUIRE(instance->State() == PlumeSystemInstanceState::Running);
    const int32 particles = disabled.NumParticles();
    const int32 spawned = disabled.Frame().totalSpawnedParticles;
    const int32 seed = disabled.Frame().instanceSeed;
    REQUIRE(particles > 0);
    REQUIRE(disabled.TickCount() > 0u);
    REQUIRE(instance->Emitter(1).ExecutionState() == PlumeExecutionState::Active);
    REQUIRE(static_cast<bool>(instance->Activate(PlumeResetMode::ResetAll)));
    CHECK(disabled.ExecutionState() == PlumeExecutionState::Disabled);
    CHECK(disabled.NumParticles() == particles);
    CHECK(disabled.Frame().totalSpawnedParticles == spawned);
    CHECK(disabled.Frame().age == 0.0f);
    CHECK(disabled.TickCount() == 0u);
    CHECK(disabled.Frame().instanceSeed != seed);
    CHECK(instance->Emitter(1).ExecutionState() == PlumeExecutionState::Active);
    CHECK(instance->State() == PlumeSystemInstanceState::PendingSpawn);
}

// 처음부터 돌 이미터가 없는 인스턴스는 Active가 된 적이 없어 완료를 알리지 않는다(만들기·다시
// 활성 모두 곧바로 Complete).
TEST(Plume_InstanceNeverActiveIsNotNotified) {
    PlumeCompiledSystemData data;
    HandOptions options;
    options.firstEnabled = false;
    MakeSystem(data, options);
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    CHECK(instance->State() == PlumeSystemInstanceState::None);
    CHECK(instance->ActualExecutionState() == PlumeExecutionState::Complete);
    Record record;
    instance->SetCompletionHandler(Recording(record));
    REQUIRE(static_cast<bool>(instance->Activate(PlumeResetMode::ResetSystem)));
    REQUIRE(static_cast<bool>(instance->Activate(PlumeResetMode::ReInit)));
    CHECK(instance->ActualExecutionState() == PlumeExecutionState::Complete);
    CHECK(batch->PendingCount() == 0);
    instance->Deactivate(true);
    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    CHECK(record.count == 0);
}

// ReInit은 User 값·변환·시드 offset·완료 처리기를 남긴다.
TEST(Plume_InstanceReInitKeepsOwnerValues) {
    PlumeCompiledSystemData data;
    MakeSystem(data, SpawningOptions());
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, OffsetStep);
    Record record;
    instance->SetCompletionHandler(Recording(record));
    SetInt(*instance, "User.SpawnCount", SpawnPerFrame);
    Transform moved;
    moved.translation = Vec3d(MovedX, 0.0, 0.0);
    REQUIRE(static_cast<bool>(instance->SetTransform(moved)));
    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    REQUIRE(static_cast<bool>(instance->Activate(PlumeResetMode::ReInit)));
    CHECK(instance->Users().GetInt("User.SpawnCount").Value() == SpawnPerFrame);
    CHECK(instance->GetTransform().translation.x == MovedX);
    CHECK(instance->RandomSeedOffset() == OffsetStep);
    Tick(*batch, FrameDelta, time);
    CHECK(instance->Emitter(0).NumParticles() == SpawnPerFrame);
    CHECK(IntAt(*batch, TagInt, 0) == PlumeSeedWithOffset(SystemSeed, OffsetStep));
    instance->Deactivate(true);
    CHECK(record.count == 1);
}

// Disabled 요청(8.17.3절, PUD138): 곧바로 실제·요청 Disabled·묶음 밖·이미터 Disabled·입자 0이고
// 알리지 않는다. 그 뒤 요청은 무시되고 Activate(ResetSystem)은 ReInit이 된다. Running이면 행을
// 바꿔 지운다(마지막 행 인스턴스가 그 자리로), PendingSpawn이면 대기 목록에서 뺀다.
TEST(Plume_InstanceDisabledRequest) {
    PlumeCompiledSystemData data;
    MakeSystem(data, SpawningOptions());
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* first = Add(*batch, stream, 0);
    PlumeSystemInstance* second = Add(*batch, stream, OffsetStep);
    PlumeSystemInstance* third = Add(*batch, stream, 2 * OffsetStep);
    Record record;
    first->SetCompletionHandler(Recording(record));
    SetInt(*first, "User.SpawnCount", SpawnPerFrame);
    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    Tick(*batch, FrameDelta, time);
    const PlumeEmitterInstance* emitter = &first->Emitter(0);
    REQUIRE(emitter->NumParticles() > 0);

    first->SetRequestedExecutionState(PlumeExecutionState::Disabled);
    CHECK(first->State() == PlumeSystemInstanceState::None);
    CHECK(first->ActualExecutionState() == PlumeExecutionState::Disabled);
    CHECK(first->RequestedExecutionState() == PlumeExecutionState::Disabled);
    CHECK(&first->Emitter(0) == emitter);
    CHECK(emitter->ExecutionState() == PlumeExecutionState::Disabled);
    CHECK(emitter->NumParticles() == 0);
    REQUIRE(batch->RunningCount() == 2);
    CHECK(batch->Running(0) == third);
    CHECK(batch->Running(1) == second);
    CHECK(IntAt(*batch, TagInt, 0) == PlumeSeedWithOffset(SystemSeed, 2 * OffsetStep));
    CHECK(record.count == 0);

    first->SetRequestedExecutionState(PlumeExecutionState::Active);
    first->Deactivate(false);
    CHECK(first->RequestedExecutionState() == PlumeExecutionState::Disabled);
    first->Deactivate(true);
    CHECK(record.count == 0);
    Tick(*batch, FrameDelta, time);
    CHECK(batch->RunningCount() == 2);

    REQUIRE(static_cast<bool>(first->Activate(PlumeResetMode::ResetSystem)));
    CHECK(first->State() == PlumeSystemInstanceState::PendingSpawn);
    CHECK(first->ActualExecutionState() == PlumeExecutionState::Active);
    CHECK(first->RequestedExecutionState() == PlumeExecutionState::Active);
    CHECK(first->Emitter(0).ExecutionState() == PlumeExecutionState::Active);
    Tick(*batch, FrameDelta, time);
    CHECK(first->State() == PlumeSystemInstanceState::Running);
    CHECK(first->Emitter(0).NumParticles() == SpawnPerFrame);

    PlumeSystemInstance* pending = Add(*batch, stream, 3 * OffsetStep);
    REQUIRE(batch->PendingCount() == 1);
    pending->SetRequestedExecutionState(PlumeExecutionState::Disabled);
    CHECK(batch->PendingCount() == 0);
    CHECK(pending->State() == PlumeSystemInstanceState::None);
    CHECK(pending->ActualExecutionState() == PlumeExecutionState::Disabled);
    CHECK(pending->Emitter(0).ExecutionState() == PlumeExecutionState::Disabled);
    CHECK(pending->Emitter(0).NumParticles() == 0);
    Tick(*batch, FrameDelta, time);
    CHECK(batch->RunningCount() == 3);
}

// 활성 차례(8.17.4절): Running 중 Activate는 행을 지우고(마지막 행이 그 자리로) 대기 목록 끝에
// 넣는다. PendingSpawn 중 Activate는 대기 목록 끝으로 다시 가고 시드를 다시 뽑는다. PendingSpawn의
// Deactivate(false)는 요청만, Deactivate(true)는 곧바로 완료(알림 참)다.
TEST(Plume_InstanceActivateOrder) {
    PlumeCompiledSystemData data;
    MakeSystem(data);
    HandSettings hand(data, false);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* first = Add(*batch, stream, 0);
    PlumeSystemInstance* second = Add(*batch, stream, OffsetStep);
    const int32 firstSeed = first->RandomSeed();
    REQUIRE(static_cast<bool>(first->Activate(PlumeResetMode::ResetSystem)));
    CHECK(first->RandomSeed() != firstSeed);
    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    REQUIRE(batch->RunningCount() == 2);
    CHECK(batch->Running(0) == second);
    CHECK(batch->Running(1) == first);

    REQUIRE(static_cast<bool>(second->Activate(PlumeResetMode::ResetSystem)));
    REQUIRE(batch->RunningCount() == 1);
    CHECK(batch->Running(0) == first);
    CHECK(first->State() == PlumeSystemInstanceState::Running);
    CHECK(IntAt(*batch, TagInt, 0) == PlumeSeedWithOffset(first->RandomSeed(), 0));
    CHECK(batch->PendingCount() == 1);
    Tick(*batch, FrameDelta, time);
    REQUIRE(batch->RunningCount() == 2);
    CHECK(batch->Running(1) == second);
    CHECK(second->TickCount() == 1);

    PlumeSystemInstance* third = Add(*batch, stream, 2 * OffsetStep);
    Record record;
    third->SetCompletionHandler(Recording(record));
    third->Deactivate(false);
    CHECK(third->State() == PlumeSystemInstanceState::PendingSpawn);
    CHECK(third->RequestedExecutionState() == PlumeExecutionState::Inactive);
    third->Deactivate(true);
    CHECK(third->State() == PlumeSystemInstanceState::None);
    CHECK(third->ActualExecutionState() == PlumeExecutionState::Complete);
    CHECK(batch->PendingCount() == 0);
    REQUIRE(record.count == 1);
    CHECK(record.external[0]);
}

// 시드(PUD139): 같은 stream 상태면 같은 시드이고(차례 = 이미터 slot → 인스턴스), 활성마다(모드
// 셋 모두) 이미터 InstanceSeed·인스턴스 시드를 새로 뽑는다. 결정 모드면 인스턴스 시드는 설정
// randomSeed 그대로이고 이미터 InstanceSeed만 새로 뽑는다.
TEST(Plume_InstanceSeedsFollowStream) {
    PlumeCompiledSystemData data;
    HandOptions options;
    options.secondEmitter = true;
    options.secondEmitterColumn = EmitterStateVariable;
    MakeSystem(data, options);
    HandSettings hand(data, false);
    UniquePtr<PlumeSystemBatch> left = MakeBatch(hand.settings);
    UniquePtr<PlumeSystemBatch> right = MakeBatch(hand.settings);
    RandomStream leftStream(HostSeed, PlumeHostRandomStream);
    RandomStream rightStream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* leftInstance = Add(*left, leftStream, 0);
    PlumeSystemInstance* rightInstance = Add(*right, rightStream, 0);
    for (int32 round = 0; round < WarmFrames; ++round) {
        CHECK(leftInstance->RandomSeed() == rightInstance->RandomSeed());
        CHECK(leftInstance->Emitter(0).Frame().instanceSeed ==
              rightInstance->Emitter(0).Frame().instanceSeed);
        CHECK(leftInstance->Emitter(1).Frame().instanceSeed ==
              rightInstance->Emitter(1).Frame().instanceSeed);
        CHECK(leftInstance->Emitter(0).Frame().instanceSeed !=
              leftInstance->Emitter(1).Frame().instanceSeed);
        const int32 before = leftInstance->RandomSeed();
        const int32 emitterBefore[2] = {leftInstance->Emitter(0).Frame().instanceSeed,
                                        leftInstance->Emitter(1).Frame().instanceSeed};
        const PlumeResetMode modes[] = {PlumeResetMode::ResetAll, PlumeResetMode::ResetSystem,
                                        PlumeResetMode::ReInit};
        const PlumeResetMode mode = modes[round % 3];
        REQUIRE(static_cast<bool>(leftInstance->Activate(mode)));
        REQUIRE(static_cast<bool>(rightInstance->Activate(mode)));
        CHECK(leftInstance->RandomSeed() != before);
        CHECK(leftInstance->Emitter(0).Frame().instanceSeed != emitterBefore[0]);
        CHECK(leftInstance->Emitter(1).Frame().instanceSeed != emitterBefore[1]);
    }

    HandSettings deterministic(data, true);
    UniquePtr<PlumeSystemBatch> fixed = MakeBatch(deterministic.settings);
    RandomStream fixedStream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* fixedInstance = Add(*fixed, fixedStream, 0);
    const int32 fixedEmitterSeed = fixedInstance->Emitter(0).Frame().instanceSeed;
    CHECK(fixedInstance->RandomSeed() == SystemSeed);
    REQUIRE(static_cast<bool>(fixedInstance->Activate(PlumeResetMode::ResetSystem)));
    CHECK(fixedInstance->RandomSeed() == SystemSeed);
    CHECK(fixedInstance->Emitter(0).Frame().instanceSeed != fixedEmitterSeed);

    // 같은 stream에서 차례대로 뽑은 값과 같다: 이미터 slot마다 하나, 그다음 인스턴스 시드.
    RandomStream replay(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* replayed = Add(*left, replay, 0);
    RandomStream expected(HostSeed, PlumeHostRandomStream);
    int32 seeds[2] = {};
    const int32 instanceSeed =
        PlumeDrawInstanceSeeds(hand.settings, expected, Span<int32>(seeds), true);
    CHECK(replayed->RandomSeed() == instanceSeed);
    CHECK(replayed->Emitter(0).Frame().instanceSeed == seeds[0]);
    CHECK(replayed->Emitter(1).Frame().instanceSeed == seeds[1]);
}

// 알림 차례(PUD140): 한 Tick에서 끝난 인스턴스는 완료 차례로 알린다. 처리기가 없거나 비면 알리지
// 않고, 처리기는 완료마다 남는다.
TEST(Plume_InstanceNotificationOrder) {
    PlumeCompiledSystemData data;
    MakeSystem(data);
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instances[FourInstances] = {};
    Record record;
    for (int32 index = 0; index < FourInstances; ++index) {
        instances[index] = Add(*batch, stream, index * OffsetStep);
        if (index != 2) {
            instances[index]->SetCompletionHandler(Recording(record));
        }
    }

    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    for (PlumeSystemInstance* instance : instances) {
        SetState(*instance, PlumeExecutionState::Complete);
    }

    // 행 [0, 1, 2, 3]: 0이 끝나면 3이 그 자리로 와 다시 보고(끝남), 그다음 2, 1 차례다.
    Tick(*batch, FrameDelta, time);
    REQUIRE(record.count == 3);
    CHECK(record.order[0] == instances[0]);
    CHECK(record.order[1] == instances[3]);
    CHECK(record.order[2] == instances[1]);
    for (int32 index = 0; index < record.count; ++index) {
        CHECK(!record.external[index]);
    }

    instances[1]->SetCompletionHandler(PlumeCompletionHandler());
    for (PlumeSystemInstance* instance : instances) {
        SetState(*instance, PlumeExecutionState::Active);
        REQUIRE(static_cast<bool>(instance->Activate(PlumeResetMode::ResetSystem)));
    }

    Tick(*batch, FrameDelta, time);
    instances[0]->Deactivate(true);
    instances[1]->Deactivate(true);
    REQUIRE(record.count == 4);
    CHECK(record.order[3] == instances[0]);
    CHECK(record.external[3]);
}

// 알림 안 API(8.17.6절): 자기 Activate(다시 돈다), 아직 알리지 않은 다른 인스턴스 Activate(그
// 알림은 빠진다), Deactivate(true)(새 알림이 차례 끝에), AddInstance(다음 Tick부터), 처리기 바꾸기
// (새 처리기가 남는다), Tick(WrongContext).
struct ReentryContext {
    PlumeSystemBatch* batch = nullptr;
    RandomStream* stream = nullptr;
    PlumeSystemInstance* other = nullptr;
    PlumeSystemInstance* added = nullptr;
    Record record;
    ErrorCode tickError = ErrorCode::None;
    int32 replaced = 0;
};

TEST(Plume_InstanceNotificationReentry) {
    PlumeCompiledSystemData data;
    MakeSystem(data);
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    ReentryContext context;
    context.batch = batch.Get();
    context.stream = &stream;
    PlumeSystemInstance* self = Add(*batch, stream, 0);
    PlumeSystemInstance* skipped = Add(*batch, stream, OffsetStep);
    PlumeSystemInstance* stopped = Add(*batch, stream, 2 * OffsetStep);
    context.other = skipped;
    self->SetCompletionHandler(PlumeCompletionHandler::CreateLambda(
        [&context](PlumeSystemInstance& done, bool external) noexcept {
            Note(context.record, done, external);
            PlumeBatchTickArgs args;
            context.tickError = context.batch->Tick(args).Error();
            SetState(done, PlumeExecutionState::Active);
            SetState(*context.other, PlumeExecutionState::Active);
            Need(static_cast<bool>(done.Activate(PlumeResetMode::ResetSystem)), "self activate");
            Need(static_cast<bool>(context.other->Activate(PlumeResetMode::ResetSystem)),
                 "other activate");
            auto added = context.batch->AddInstance({}, *context.stream);
            Need(static_cast<bool>(added), "add in handler");
            context.added = added.Value();
            done.SetCompletionHandler(PlumeCompletionHandler::CreateLambda(
                [&context](PlumeSystemInstance& again, bool external) noexcept {
                    ++context.replaced;
                    Note(context.record, again, external);
                }));
        }));
    skipped->SetCompletionHandler(Recording(context.record));
    stopped->SetCompletionHandler(PlumeCompletionHandler::CreateLambda(
        [&context](PlumeSystemInstance& done, bool external) noexcept {
            Note(context.record, done, external);
        }));
    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    SetState(*self, PlumeExecutionState::Complete);
    SetState(*skipped, PlumeExecutionState::Complete);
    Tick(*batch, FrameDelta, time);
    REQUIRE(context.record.count == 1);
    CHECK(context.record.order[0] == self);
    CHECK(context.tickError == ErrorCode::WrongContext);
    CHECK(self->State() == PlumeSystemInstanceState::PendingSpawn);
    CHECK(skipped->State() == PlumeSystemInstanceState::PendingSpawn);
    REQUIRE(context.added != nullptr);
    CHECK(context.added->State() == PlumeSystemInstanceState::PendingSpawn);
    CHECK(batch->PendingCount() == 3);
    Tick(*batch, FrameDelta, time);
    CHECK(batch->RunningCount() == 4);

    // 알림 안에서 바꾼 처리기가 남았다(원래 처리기로 되돌리지 않는다).
    self->Deactivate(true);
    CHECK(context.replaced == 1);
    REQUIRE(context.record.count == 2);
    CHECK(context.record.external[1]);

    // 알림 안 Deactivate(true)가 넣은 알림은 차례 끝에 같은 반복이 알린다.
    self->SetCompletionHandler(PlumeCompletionHandler::CreateLambda(
        [&context, stopped](PlumeSystemInstance& done, bool external) noexcept {
            Note(context.record, done, external);
            stopped->Deactivate(true);
        }));
    REQUIRE(static_cast<bool>(self->Activate(PlumeResetMode::ResetSystem)));
    Tick(*batch, FrameDelta, time);
    self->Deactivate(true);
    REQUIRE(context.record.count == 4);
    CHECK(context.record.order[2] == self);
    CHECK(context.record.order[3] == stopped);
    CHECK(context.record.external[3]);
    CHECK(context.replaced == 1);
}

// 알림 안 RemoveInstance(자기·다른 인스턴스): 자기는 알림이 끝난 뒤 없어지고(다시 지우면 NotFound),
// 아직 알리지 않은 다른 인스턴스는 알리지 않고 지운다.
struct RemovalContext {
    PlumeSystemBatch* batch = nullptr;
    PlumeSystemInstance* other = nullptr;
    Record record;
    ErrorCode selfRemoved = ErrorCode::None;
    ErrorCode removedTwice = ErrorCode::None;
    ErrorCode otherRemoved = ErrorCode::None;
    ErrorCode activateRemoved = ErrorCode::None;
    PlumeExecutionState removedState = PlumeExecutionState::Active;
};

TEST(Plume_InstanceRemovedInNotification) {
    PlumeCompiledSystemData data;
    MakeSystem(data);
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    RemovalContext context;
    context.batch = batch.Get();
    PlumeSystemInstance* self = Add(*batch, stream, 0);
    PlumeSystemInstance* other = Add(*batch, stream, OffsetStep);
    PlumeSystemInstance* kept = Add(*batch, stream, 2 * OffsetStep);
    context.other = other;
    self->SetCompletionHandler(PlumeCompletionHandler::CreateLambda(
        [&context](PlumeSystemInstance& done, bool external) noexcept {
            Note(context.record, done, external);
            context.selfRemoved = context.batch->RemoveInstance(&done).Error();
            context.removedTwice = context.batch->RemoveInstance(&done).Error();
            // 지운 인스턴스는 알림이 끝날 때까지 살아 있지만 다시 쓸 수 없다.
            context.activateRemoved = done.Activate(PlumeResetMode::ResetSystem).Error();
            done.Deactivate(true);
            done.SetRequestedExecutionState(PlumeExecutionState::Disabled);
            context.removedState = done.ActualExecutionState();
            context.otherRemoved = context.batch->RemoveInstance(context.other).Error();
        }));
    other->SetCompletionHandler(Recording(context.record));
    kept->SetCompletionHandler(Recording(context.record));
    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    SetState(*self, PlumeExecutionState::Complete);
    SetState(*other, PlumeExecutionState::Complete);
    SetState(*kept, PlumeExecutionState::Complete);
    Tick(*batch, FrameDelta, time);
    CHECK(context.selfRemoved == ErrorCode::None);
    CHECK(context.removedTwice == ErrorCode::NotFound);
    CHECK(context.otherRemoved == ErrorCode::None);
    CHECK(context.activateRemoved == ErrorCode::WrongContext);
    CHECK(context.removedState == PlumeExecutionState::Complete);
    CHECK(batch->PendingCount() == 0);
    REQUIRE(context.record.count == 2);
    CHECK(context.record.order[0] == self);
    CHECK(context.record.order[1] == kept);
    CHECK(batch->RemoveInstance(self).Error() == ErrorCode::NotFound);
    CHECK(batch->RemoveInstance(other).Error() == ErrorCode::NotFound);
    REQUIRE(static_cast<bool>(batch->RemoveInstance(kept)));
}

// 알림 안에서 아직 알리지 않은 인스턴스에 Disabled를 요청하면 그 알림은 빠진다(PUD138 — UE
// Cleanup은 그 인스턴스를 그 프레임 완료 전에 뺀다). 알리기를 기다리는 인스턴스는 이미 완료라
// Deactivate(true)는 아무것도 하지 않고 그 알림은 external 거짓 그대로다(8.17.6절 — UE는 그
// 자리에서 알리므로 다르다).
struct CancelContext {
    PlumeSystemInstance* disabled = nullptr;
    PlumeSystemInstance* stopped = nullptr;
    Record record;
};

TEST(Plume_InstanceNotificationCancelledByDisabled) {
    PlumeCompiledSystemData data;
    MakeSystem(data);
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    CancelContext context;
    PlumeSystemInstance* first = Add(*batch, stream, 0);
    context.disabled = Add(*batch, stream, OffsetStep);
    context.stopped = Add(*batch, stream, 2 * OffsetStep);
    first->SetCompletionHandler(PlumeCompletionHandler::CreateLambda(
        [&context](PlumeSystemInstance& done, bool external) noexcept {
            Note(context.record, done, external);
            context.disabled->SetRequestedExecutionState(PlumeExecutionState::Disabled);
            context.stopped->Deactivate(true);
        }));
    context.disabled->SetCompletionHandler(Recording(context.record));
    context.stopped->SetCompletionHandler(Recording(context.record));
    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    SetState(*first, PlumeExecutionState::Complete);
    SetState(*context.disabled, PlumeExecutionState::Complete);
    SetState(*context.stopped, PlumeExecutionState::Complete);
    Tick(*batch, FrameDelta, time);
    REQUIRE(context.record.count == 2);
    CHECK(context.record.order[0] == first);
    CHECK(context.record.order[1] == context.stopped);
    CHECK(!context.record.external[1]);
    CHECK(CountOf(context.record, context.disabled) == 0);
    CHECK(context.disabled->ActualExecutionState() == PlumeExecutionState::Disabled);
    CHECK(context.disabled->RequestedExecutionState() == PlumeExecutionState::Disabled);
}

// 행 지우기 실패(8.17.8절): 읽는 쪽이 인스턴스 버퍼를 모두 쥐면 Running 인스턴스의 Activate가 행을
// 지우지 못한다. 묶음 Disabled(경고 한 번)·모든 인스턴스 마무리·알림이고 Activate는 성공이다. 빈
// 버퍼도 잡지 못해 현재 버퍼 없이 남는다(경고). RemoveInstance도 같은 규칙으로 인스턴스를 지운다.
TEST(Plume_InstanceRowRemovalFailureDisablesBatch) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeCompiledSystemData data;
    MakeSystem(data);
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* first = Add(*batch, stream, 0);
    PlumeSystemInstance* second = Add(*batch, stream, OffsetStep);
    Record record;
    first->SetCompletionHandler(Recording(record));
    second->SetCompletionHandler(Recording(record));
    float time = 0.0f;
    // 렌더러처럼 Tick마다 새 현재 버퍼에 읽기 참조를 잡아 MaxBuffers개를 모두 쥔다(Tick은 쥐지 않은
    // 버퍼를 새 현재 버퍼로 쓰므로 쥔 버퍼는 모두 다르다).
    ParticleBuffer* held[ParticleSet::MaxBuffers] = {};
    for (int32 index = 0; index < ParticleSet::MaxBuffers; ++index) {
        Tick(*batch, FrameDelta, time);
        REQUIRE(!batch->IsDisabled());
        held[index] = const_cast<ParticleBuffer*>(batch->InstanceData().CurrentData());
        held[index]->AddReadRef();
    }

    REQUIRE(batch->InstanceData().BufferCount() == ParticleSet::MaxBuffers);
    REQUIRE(static_cast<bool>(first->Activate(PlumeResetMode::ResetSystem)));
    CHECK(batch->IsDisabled());
    CHECK(batch->RunningCount() == 0);
    CHECK(batch->InstanceData().CurrentData() == nullptr);
    CHECK(first->State() == PlumeSystemInstanceState::None);
    CHECK(second->ActualExecutionState() == PlumeExecutionState::Disabled);
    REQUIRE(record.count == 2);
    CHECK(!record.external[0]);
    CHECK(!record.external[1]);
    CHECK(logs.Count(DisabledTemplate) == 1);
    CHECK(logs.Count(NoInstanceBufferTemplate) == 1);
    REQUIRE(static_cast<bool>(batch->RemoveInstance(second)));
    REQUIRE(static_cast<bool>(batch->RemoveInstance(first)));
    for (ParticleBuffer* buffer : held) {
        buffer->ReleaseReadRef();
    }
}

// 묶음 Disabled(8.17.8절): 실행 실패가 모든 인스턴스를 마무리하고 알린다(external 거짓). 그 뒤
// Activate(None 밖)는 WrongContext, None은 성공, Deactivate·SetRequestedExecutionState는 아무것도
// 하지 않고 RemoveInstance는 된다.
TEST(Plume_InstanceBatchDisabledApis) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeCompiledSystemData data;
    HandOptions options;
    options.updateFault = ScriptFault::DropRows;
    MakeSystem(data, options);
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* first = Add(*batch, stream, 0);
    PlumeSystemInstance* second = Add(*batch, stream, OffsetStep);
    Record record;
    first->SetCompletionHandler(Recording(record));
    second->SetCompletionHandler(Recording(record));
    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    REQUIRE(batch->IsDisabled());
    REQUIRE(record.count == 2);
    CHECK(record.order[0] == first);
    CHECK(record.order[1] == second);
    CHECK(!record.external[0]);
    CHECK(!record.external[1]);
    CHECK(logs.Count(DisabledTemplate) == 1);

    CHECK(first->Activate(PlumeResetMode::ResetAll).Error() == ErrorCode::WrongContext);
    CHECK(first->Activate(PlumeResetMode::ReInit).Error() == ErrorCode::WrongContext);
    CHECK(static_cast<bool>(first->Activate(PlumeResetMode::None)));
    first->Deactivate(false);
    first->Deactivate(true);
    first->SetRequestedExecutionState(PlumeExecutionState::Disabled);
    CHECK(first->ActualExecutionState() == PlumeExecutionState::Disabled);
    CHECK(first->RequestedExecutionState() == PlumeExecutionState::Complete);
    CHECK(first->State() == PlumeSystemInstanceState::None);
    CHECK(record.count == 2);
    REQUIRE(static_cast<bool>(batch->RemoveInstance(first)));
    REQUIRE(static_cast<bool>(batch->RemoveInstance(second)));
}

// 호스트 재진입(8.17.6절): 알림 안 호스트 Tick·RemoveSystem·다른 호스트 묶음 Tick은 WrongContext,
// AddSystem은 되고 새 묶음은 다음 호스트 Tick부터 돈다. 호스트 Tick 밖에서 알림을 돌리는 묶음도
// 지울 수 없고 호스트 Tick도 막힌다(다른 묶음 Tick은 된다).
struct HostContext {
    PlumeSimulationHost* host = nullptr;
    PlumeSystemBatch* batch = nullptr;
    PlumeSystemBatch* other = nullptr; // 같은 호스트의 다른 묶음
    const PlumeSystemSimSettings* settings = nullptr;
    PlumeSystemBatch* added = nullptr;
    ErrorCode tickError = ErrorCode::None;
    ErrorCode removeError = ErrorCode::None;
    ErrorCode otherTickError = ErrorCode::None;
    int32 calls = 0;
};

TEST(Plume_SimulationHostReentry) {
    PlumeCompiledSystemData data;
    MakeSystem(data);
    HandSettings hand(data);
    PlumeSimulationHostSettings hostSettings;
    hostSettings.seed = HostSeed;
    PlumeSimulationHost host(hostSettings);
    auto batch = host.AddSystem(hand.settings);
    REQUIRE(static_cast<bool>(batch));
    auto other = host.AddSystem(hand.settings);
    REQUIRE(static_cast<bool>(other));
    auto instance = batch.Value()->AddInstance(PlumeInstanceSimSettings{});
    REQUIRE(static_cast<bool>(instance));
    HostContext context;
    context.host = &host;
    context.batch = batch.Value();
    context.other = other.Value();
    context.settings = &hand.settings;
    instance.Value()->SetCompletionHandler(
        PlumeCompletionHandler::CreateLambda([&context](PlumeSystemInstance&, bool) noexcept {
            ++context.calls;
            context.tickError = context.host->Tick(FrameDelta).Error();
            context.removeError = context.host->RemoveSystem(context.batch).Error();
            // 호스트 Tick 안에서 다른 호스트 묶음을 따로 돌면 한 프레임 두 번 돈다.
            PlumeBatchTickArgs args;
            context.otherTickError = context.other->Tick(args).Error();
            if (context.added == nullptr) {
                auto added = context.host->AddSystem(*context.settings);
                Need(static_cast<bool>(added), "host add in handler");
                context.added = added.Value();
                Need(static_cast<bool>(context.added->AddInstance(PlumeInstanceSimSettings{})),
                     "host instance in handler");
            }
        }));
    REQUIRE(static_cast<bool>(host.Tick(FrameDelta)));
    SetState(*instance.Value(), PlumeExecutionState::Complete);
    REQUIRE(static_cast<bool>(host.Tick(FrameDelta)));
    CHECK(context.calls == 1);
    CHECK(context.tickError == ErrorCode::WrongContext);
    CHECK(context.removeError == ErrorCode::WrongContext);
    CHECK(context.otherTickError == ErrorCode::WrongContext);
    REQUIRE(context.added != nullptr);
    CHECK(host.SystemCount() == 3);
    CHECK(context.added->TickCount() == 0u);
    CHECK(context.added->PendingCount() == 1);
    REQUIRE(static_cast<bool>(host.Tick(FrameDelta)));
    CHECK(context.added->TickCount() == 1u);
    CHECK(context.added->RunningCount() == 1);

    // 호스트 Tick 밖: Deactivate(true)가 돌리는 알림 안에서도 호스트 Tick·묶음 지우기는
    // WrongContext이고 시간은 그대로다.
    SetState(*instance.Value(), PlumeExecutionState::Active);
    REQUIRE(static_cast<bool>(instance.Value()->Activate(PlumeResetMode::ResetSystem)));
    context.tickError = ErrorCode::None;
    context.removeError = ErrorCode::None;
    context.otherTickError = ErrorCode::NotFound;
    const float before = host.Time();
    instance.Value()->Deactivate(true);
    CHECK(context.calls == 2);
    CHECK(context.removeError == ErrorCode::WrongContext);
    // 호스트 Tick 밖이면 다른 호스트 묶음의 Tick은 막지 않는다.
    CHECK(context.otherTickError == ErrorCode::None);
    CHECK(context.tickError == ErrorCode::WrongContext);
    CHECK(host.Time() == before);
    CHECK(host.SystemCount() == 3);
    REQUIRE(static_cast<bool>(host.RemoveSystem(context.batch)));
    CHECK(host.SystemCount() == 2);
}

} // namespace plume_instance_lifecycle_tests_file
