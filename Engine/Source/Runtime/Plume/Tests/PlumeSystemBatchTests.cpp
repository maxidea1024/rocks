#include <PlumeTestFixtures/PlumeHandSystem.h>

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <Plume/ParticleSet.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeControlColumns.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeEngineConstants.h>
#include <Plume/PlumeParameterColumns.h>
#include <Plume/PlumeSimSeeds.h>
#include <Plume/PlumeSystemBatch.h>
#include <PlumeVm/PlumeVmProgramBuilder.h>
#include <TestSupport/Test.h>

#include <string.h>

// PU5b2 시스템 묶음 시험이다(Docs/Design/Plume/08-Simulation/08.16-Pu5bSimulationCore.ko.md 8.16.6·
// 8.16.9절). 손으로 조립한 시스템(PlumeVmProgramBuilder — 시스템 생성·갱신이 매개변수 열과 dt
// uniform을 인스턴스 열에 옮기고 갱신은 프레임 수 열을 1 늘린다)으로 묶음 만들기 검사, 인스턴스
// 추가·생성 행 묶기·짧은 갱신 dt, 행 바꿔 지우기, 실행 상태 옮기기·완료 처리, 꺼진 이미터, 실행
// 실패 Disabled를 본다. 실제 모듈 사슬과의 bit 비교는 PlumeCook
// 시험(PlumeSystemBatchChainTests.cpp)이다.
namespace plume_system_batch_tests_file {

using namespace rocks;
using namespace plume_hand_test;

// 묶음 만들기 검사: compiled 없음·이미터 설정 수 다름 InvalidArgument, 잘린 프로그램·uniform 수·
// 쓰지 않는 인스턴스 열·제어 열 범위·크기·매개변수 layout 불일치 CorruptData.
TEST(Plume_SystemBatchCreateErrors) {
    {
        PlumeSystemSimSettings settings;
        CHECK(PlumeSystemBatch::Create(settings).Error() == ErrorCode::InvalidArgument);
    }

    {
        PlumeCompiledSystemData data;
        MakeSystem(data);
        HandSettings hand(data);
        hand.settings.emitters = Span<const PlumeEmitterSimSettings>(hand.emitters, 2);
        CHECK(PlumeSystemBatch::Create(hand.settings).Error() == ErrorCode::InvalidArgument);
        hand.settings.emitters = Span<const PlumeEmitterSimSettings>(hand.emitters, 1);
        CHECK(static_cast<bool>(PlumeSystemBatch::Create(hand.settings)));
    }

    HandOptions corrupt[7];
    corrupt[0].truncateSpawn = true;
    corrupt[1].extraUniforms = 1;
    corrupt[2].updateFault = ScriptFault::SkipColumn;
    corrupt[3].systemStateColumn = OutOfRangeVariable;
    corrupt[4].emitterStateColumn = AgeVariable;
    corrupt[5].spawnInfoOnInt = true;
    corrupt[6].dropAgeParameter = true;
    for (const HandOptions& options : corrupt) {
        PlumeCompiledSystemData data;
        MakeSystem(data, options);
        HandSettings hand(data);
        CHECK(PlumeSystemBatch::Create(hand.settings).Error() == ErrorCode::CorruptData);
    }

    // 컴파일 결과 externals에 없는 외부 함수 선언은 결합 대조 실패다(PU8d1 — 09.10.5절).
    HandOptions external;
    external.spawnExternal = true;
    PlumeCompiledSystemData data;
    MakeSystem(data, external);
    HandSettings hand(data);
    CHECK(PlumeSystemBatch::Create(hand.settings).Error() == ErrorCode::CorruptData);
}

// 인스턴스 넷 → 프레임 0(생성 + 짧은 갱신 dt 0.0001, tick 0, 나이 0, 인스턴스 수 0) → 프레임 1(dt,
// tick 1, 인스턴스 수 4) → 둘 추가(새 행: 생성 행 묶기·짧은 갱신·인스턴스 수 = 이전 수 4) → 가운데
// 행 제거(마지막 행이 옮겨 옴, 읽기 참조 버퍼는 그대로) → PendingSpawn 제거 → dt < 1e-8 프레임.
TEST(Plume_SystemBatchInstancesAndRows) {
    PlumeCompiledSystemData data;
    MakeSystem(data);
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instances[6] = {};
    for (int32 index = 0; index < 4; ++index) {
        instances[index] = Add(*batch, stream, index * OffsetStep);
        CHECK(instances[index]->State() == PlumeSystemInstanceState::PendingSpawn);
        CHECK(instances[index]->RandomSeed() == SystemSeed);
        CHECK(instances[index]->RandomSeedOffset() == index * OffsetStep);
    }

    CHECK(batch->PendingCount() == 4);
    CHECK(batch->RunningCount() == 0);
    // User 기본값과 position User(원값).
    CHECK(instances[0]->Users().GetInt("User.State").Value() == 0);
    CHECK(instances[0]->Users().GetPosition("User.Where").Value() == hand.where);

    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    CHECK(batch->TickCount() == 1);
    CHECK(batch->PendingCount() == 0);
    REQUIRE(batch->RunningCount() == 4);
    for (usize row = 0; row < 4; ++row) {
        CHECK(batch->Running(row) == instances[row]);
        CHECK(RowIs(*batch, row, SystemSeed + static_cast<int32>(row) * OffsetStep, 0, 0, 1, 0.0f,
                    ShortDelta));
    }

    CHECK(instances[0]->State() == PlumeSystemInstanceState::Running);
    CHECK(instances[0]->Age() == FrameDelta);
    CHECK(instances[0]->TickCount() == 1);
    CHECK(instances[0]->Frame().systemTickCount == 0);
    CHECK(instances[0]->Frame().inverseDeltaTime == 1.0f / FrameDelta);

    Tick(*batch, FrameDelta, time);
    for (usize row = 0; row < 4; ++row) {
        CHECK(RowIs(*batch, row, SystemSeed + static_cast<int32>(row) * OffsetStep, 1, 4, 2,
                    FrameDelta, FrameDelta));
    }

    CHECK(instances[1]->Frame().numSystemInstances == 4);
    CHECK(instances[1]->Frame().time == time);

    instances[4] = Add(*batch, stream, 4 * OffsetStep);
    instances[5] = Add(*batch, stream, 5 * OffsetStep);
    Tick(*batch, FrameDelta, time);
    REQUIRE(batch->RunningCount() == 6);
    const float twoFrames = FrameDelta + FrameDelta;
    for (usize row = 0; row < 4; ++row) {
        CHECK(RowIs(*batch, row, SystemSeed + static_cast<int32>(row) * OffsetStep, 2, 4, 3,
                    twoFrames, FrameDelta));
    }

    CHECK(RowIs(*batch, 4, SystemSeed + 4 * OffsetStep, 0, 4, 1, 0.0f, ShortDelta));
    CHECK(RowIs(*batch, 5, SystemSeed + 5 * OffsetStep, 0, 4, 1, 0.0f, ShortDelta));

    // 읽기 참조가 있는 버퍼는 바꾸지 않는다(새 버퍼에 남은 행).
    const ParticleBuffer* held = batch->InstanceData().CurrentData();
    const_cast<ParticleBuffer*>(held)->AddReadRef();
    REQUIRE(static_cast<bool>(batch->RemoveInstance(instances[1])));
    CHECK(batch->InstanceData().CurrentData() != held);
    CHECK(held->InstanceCount() == 6);
    CHECK(held->Int32Component(TagInt)[1] == SystemSeed + OffsetStep);
    const_cast<ParticleBuffer*>(held)->ReleaseReadRef();
    REQUIRE(batch->RunningCount() == 5);
    CHECK(batch->Running(1) == instances[5]);
    CHECK(RowIs(*batch, 1, SystemSeed + 5 * OffsetStep, 0, 4, 1, 0.0f, ShortDelta));
    CHECK(RowIs(*batch, 0, SystemSeed, 2, 4, 3, twoFrames, FrameDelta));
    // 읽기 참조가 없으면 제자리다.
    const ParticleBuffer* current = batch->InstanceData().CurrentData();
    REQUIRE(static_cast<bool>(batch->RemoveInstance(instances[0])));
    CHECK(batch->InstanceData().CurrentData() == current);
    CHECK(batch->Running(0) == instances[4]);
    CHECK(RowIs(*batch, 0, SystemSeed + 4 * OffsetStep, 0, 4, 1, 0.0f, ShortDelta));

    // PendingSpawn 제거·모르는 인스턴스.
    PlumeSystemInstance* pending = Add(*batch, stream, 0);
    CHECK(batch->PendingCount() == 1);
    REQUIRE(static_cast<bool>(batch->RemoveInstance(pending)));
    CHECK(batch->PendingCount() == 0);
    CHECK(batch->RemoveInstance(pending).Error() == ErrorCode::NotFound);
    CHECK(batch->RemoveInstance(nullptr).Error() == ErrorCode::NotFound);

    // 남은 넷(행: 4·5·2·3 인스턴스)의 다음 프레임: 프레임 수가 이어지고 인스턴스 수는 4다.
    Tick(*batch, FrameDelta, time);
    REQUIRE(batch->RunningCount() == 4);
    CHECK(batch->Running(0) == instances[4]);
    CHECK(batch->Running(1) == instances[5]);
    CHECK(batch->Running(2) == instances[2]);
    CHECK(batch->Running(3) == instances[3]);
    CHECK(RowIs(*batch, 0, SystemSeed + 4 * OffsetStep, 1, 4, 2, FrameDelta, FrameDelta));
    CHECK(
        RowIs(*batch, 2, SystemSeed + 2 * OffsetStep, 3, 4, 4, twoFrames + FrameDelta, FrameDelta));

    // dt < 1e-8: 시스템 단계는 그대로 돈다(tick 수 +1, 나이 +dt).
    const float ageBefore = instances[2]->Age();
    Tick(*batch, TinyDelta, time);
    CHECK(batch->TickCount() == 5);
    CHECK(instances[2]->TickCount() == 5);
    CHECK(instances[2]->Age() == ageBefore + TinyDelta);
    CHECK(IntAt(*batch, FramesInt, 2) == 5);
}

// 실행 상태 옮기기: User.State(시스템)·User.EmitterState(이미터 A) 열을 프레임마다 읽는다.
// Inactive는 묶음에 남고, Complete·Disabled는 행이 빠지고 이미터는 HandleCompletion(Complete), 실행
// 상태 열이 없는 이미터 B는 Disabled, 이미터가 모두 Complete·Disabled면 시스템이 Active여도
// Complete, enum 밖 값은 묶음 Disabled.
TEST(Plume_SystemBatchExecutionStates) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeCompiledSystemData data;
    HandOptions options;
    options.secondEmitter = true;
    MakeSystem(data, options);
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* first = Add(*batch, stream, 0);
    PlumeSystemInstance* second = Add(*batch, stream, OffsetStep);
    PlumeSystemInstance* third = Add(*batch, stream, 2 * OffsetStep);
    PlumeSystemInstance* fourth = Add(*batch, stream, 3 * OffsetStep);
    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    CHECK(first->ActualExecutionState() == PlumeExecutionState::Active);
    CHECK(first->Emitter(0).ExecutionState() == PlumeExecutionState::Active);
    CHECK(first->Emitter(1).ExecutionState() == PlumeExecutionState::Disabled);

    const auto inactive = static_cast<int32>(PlumeExecutionState::Inactive);
    const auto complete = static_cast<int32>(PlumeExecutionState::Complete);
    const auto disabled = static_cast<int32>(PlumeExecutionState::Disabled);
    REQUIRE(static_cast<bool>(first->Users().SetInt("User.State", inactive)));
    REQUIRE(static_cast<bool>(first->Users().SetInt("User.EmitterState", inactive)));
    REQUIRE(static_cast<bool>(second->Users().SetInt("User.State", complete)));
    REQUIRE(static_cast<bool>(third->Users().SetInt("User.State", disabled)));
    REQUIRE(static_cast<bool>(fourth->Users().SetInt("User.EmitterState", disabled)));
    Tick(*batch, FrameDelta, time);
    CHECK(first->ActualExecutionState() == PlumeExecutionState::Inactive);
    CHECK(first->Emitter(0).ExecutionState() == PlumeExecutionState::Inactive);
    CHECK(second->ActualExecutionState() == PlumeExecutionState::Complete);
    CHECK(second->State() == PlumeSystemInstanceState::None);
    CHECK(second->Emitter(0).ExecutionState() == PlumeExecutionState::Complete);
    CHECK(third->ActualExecutionState() == PlumeExecutionState::Disabled);
    CHECK(third->State() == PlumeSystemInstanceState::None);
    CHECK(third->Emitter(0).ExecutionState() == PlumeExecutionState::Complete);
    CHECK(third->Emitter(1).ExecutionState() == PlumeExecutionState::Disabled);
    // 시스템은 Active여도 이미터가 모두 Disabled면 끝난다(UE HandleCompletion) — Disabled
    // 이미터는 강제 완료에도 그대로다.
    CHECK(fourth->ActualExecutionState() == PlumeExecutionState::Complete);
    CHECK(fourth->RequestedExecutionState() == PlumeExecutionState::Complete);
    CHECK(fourth->State() == PlumeSystemInstanceState::None);
    CHECK(fourth->Emitter(0).ExecutionState() == PlumeExecutionState::Disabled);
    REQUIRE(batch->RunningCount() == 1);
    CHECK(batch->Running(0) == first);
    CHECK(IntAt(*batch, TagInt, 0) == SystemSeed);

    // 다시 Active: 열 값대로 Inactive 이미터가 Active로 돌아온다.
    REQUIRE(static_cast<bool>(first->Users().SetInt("User.State", 0)));
    REQUIRE(static_cast<bool>(first->Users().SetInt("User.EmitterState", 0)));
    Tick(*batch, FrameDelta, time);
    CHECK(first->ActualExecutionState() == PlumeExecutionState::Active);
    CHECK(first->Emitter(0).ExecutionState() == PlumeExecutionState::Active);
    REQUIRE(static_cast<bool>(batch->RemoveInstance(second)));
    REQUIRE(static_cast<bool>(batch->RemoveInstance(third)));
    REQUIRE(static_cast<bool>(batch->RemoveInstance(fourth)));
    CHECK(logs.Count(DisabledTemplate) == 0);

    // enum 밖 값은 계약 위반이다: 묶음 Disabled·경고 한 번.
    REQUIRE(static_cast<bool>(first->Users().SetInt("User.State", 7)));
    Tick(*batch, FrameDelta, time);
    CHECK(batch->IsDisabled());
    CHECK(first->ActualExecutionState() == PlumeExecutionState::Disabled);
    CHECK(first->State() == PlumeSystemInstanceState::None);
    CHECK(logs.Count(DisabledTemplate) == 1);
}

// 꺼진 이미터: GPU·보간 생성 설정과 컴파일 생성 역할 불일치(08.18.4절)는 Disabled + 만들기 때 경고
// 한 번, 꺼진 이미터는 경고 없음. 모든
// 이미터가 Disabled면 곧바로 Complete(묶음 밖)이고 인스턴스 시드를 뽑지 않는다(비결정이어도
// randomSeed). User 기본값 크기가 틀리면 InvalidArgument이고 인스턴스를 만들지 않으며 난수를 쓰지
// 않는다.
TEST(Plume_SystemBatchDisabledEmitters) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    {
        PlumeCompiledSystemData data;
        HandOptions options;
        options.secondEmitter = true;
        MakeSystem(data, options);
        HandSettings hand(data);
        hand.emitters[0].interpolatedSpawn = PlumeInterpolatedSpawnMode::Interpolation;
        hand.emitters[1].simTarget = PlumeSimTarget::Gpu;
        // GPU 이미터의 컴파일 결과는 kernel을 가진다(08.27.4절 — 없으면 어긋남 경고).
        data.emitters[1].hasGpuKernel = true;
        UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
        CHECK(logs.Count(GpuTemplate) == 1);
        CHECK(logs.Count(GpuMismatchTemplate) == 0);
        CHECK(logs.Count(InterpolatedTemplate) == 1);
        RandomStream stream(HostSeed, PlumeHostRandomStream);
        PlumeSystemInstance* instance = Add(*batch, stream, 0);
        CHECK(instance->ActualExecutionState() == PlumeExecutionState::Complete);
        CHECK(instance->RequestedExecutionState() == PlumeExecutionState::Complete);
        CHECK(instance->State() == PlumeSystemInstanceState::None);
        CHECK(batch->PendingCount() == 0);
        CHECK(logs.Count(GpuTemplate) == 1);
        REQUIRE(static_cast<bool>(batch->RemoveInstance(instance)));
    }

    {
        // GPU 이미터 A는 상태 열이 Active여도 Disabled로 남는다(B는 같은 열로 Active).
        PlumeCompiledSystemData data;
        HandOptions options;
        options.secondEmitter = true;
        options.secondEmitterColumn = EmitterStateVariable;
        MakeSystem(data, options);
        HandSettings hand(data);
        hand.emitters[0].simTarget = PlumeSimTarget::Gpu;
        data.emitters[0].hasGpuKernel = true;
        UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
        CHECK(logs.Count(GpuTemplate) == 2);
        RandomStream stream(HostSeed, PlumeHostRandomStream);
        PlumeSystemInstance* instance = Add(*batch, stream, 0);
        float time = 0.0f;
        Tick(*batch, FrameDelta, time);
        Tick(*batch, FrameDelta, time);
        CHECK(batch->RunningCount() == 1);
        CHECK(IntAt(*batch, EmitterStateInt, 0) == static_cast<int32>(PlumeExecutionState::Active));
        CHECK(instance->Emitter(0).ExecutionState() == PlumeExecutionState::Disabled);
        CHECK(instance->Emitter(1).ExecutionState() == PlumeExecutionState::Active);
        CHECK(instance->Frame().systemNumEmittersAlive == 1);
        CHECK(instance->Frame().emitters[0].instanceSeed == 0);
        CHECK(instance->Frame().emitters[1].instanceSeed ==
              instance->Emitter(1).Frame().instanceSeed);
    }

    {
        PlumeCompiledSystemData data;
        HandOptions options;
        options.firstEnabled = false;
        options.secondEmitter = true;
        MakeSystem(data, options);
        HandSettings hand(data, false);
        UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
        RandomStream stream(HostSeed, PlumeHostRandomStream);
        PlumeSystemInstance* instance = Add(*batch, stream, 0);
        CHECK(instance->Emitter(0).ExecutionState() == PlumeExecutionState::Disabled);
        CHECK(instance->Emitter(1).ExecutionState() == PlumeExecutionState::Active);
        CHECK(instance->State() == PlumeSystemInstanceState::PendingSpawn);
        // 비결정 시스템: 이미터 InstanceSeed 둘 → 인스턴스 시드 차례로 뽑는다.
        RandomStream expected(HostSeed, PlumeHostRandomStream);
        const int32 seedA = PlumeHostRandom(expected);
        const int32 seedB = PlumeHostRandom(expected);
        CHECK(instance->Emitter(0).Frame().instanceSeed == seedA);
        CHECK(instance->Emitter(1).Frame().instanceSeed == seedB);
        CHECK(instance->RandomSeed() == PlumeHostRandom(expected));
        CHECK(instance->Emitter(1).Frame().id == 1);
        CHECK(instance->Emitter(1).Frame().randomSeed == 0);
    }

    PlumeCompiledSystemData data;
    HandOptions options;
    options.firstEnabled = false;
    MakeSystem(data, options);
    HandSettings hand(data, false);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    CHECK(logs.Count(GpuTemplate) == 2);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, OffsetStep);
    CHECK(instance->ActualExecutionState() == PlumeExecutionState::Complete);
    CHECK(instance->State() == PlumeSystemInstanceState::None);
    CHECK(instance->RandomSeed() == SystemSeed);
    RandomStream expected(HostSeed, PlumeHostRandomStream);
    (void)PlumeHostRandom(expected);
    CHECK(PlumeHostRandom(stream) == PlumeHostRandom(expected));

    // User 기본값 크기 틀림: 인스턴스를 만들지 않고 난수도 쓰지 않는다.
    PlumeCompiledSystemData active;
    MakeSystem(active);
    HandSettings wrong(active);
    wrong.users[0].value = wrong.users[0].value.Slice(0, 2);
    UniquePtr<PlumeSystemBatch> wrongBatch = MakeBatch(wrong.settings);
    RandomStream untouched(HostSeed, PlumeHostRandomStream);
    CHECK(wrongBatch->AddInstance({}, untouched).Error() == ErrorCode::InvalidArgument);
    CHECK(wrongBatch->PendingCount() == 0);
    RandomStream fresh(HostSeed, PlumeHostRandomStream);
    CHECK(PlumeHostRandom(untouched) == PlumeHostRandom(fresh));
    HandSettings wrongWhere(active);
    wrongWhere.users[2].value = wrongWhere.users[2].value.Slice(0, sizeof(Vec3));
    UniquePtr<PlumeSystemBatch> whereBatch = MakeBatch(wrongWhere.settings);
    CHECK(whereBatch->AddInstance({}, untouched).Error() == ErrorCode::InvalidArgument);
}

// 실행 실패: 시스템 갱신이 행을 버리면(실행 보고 행 수 ≠ 실행 행 수) 묶음 Disabled·모든 인스턴스
// Disabled·경고 한 번이고 Tick은 성공이다. 그 뒤 Tick은 아무것도 하지 않고 AddInstance는
// WrongContext, RemoveInstance는 된다.
TEST(Plume_SystemBatchFailureDisables) {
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
    float time = 0.0f;
    // dt 계약 위반은 InvalidArgument이고 아무것도 바꾸지 않는다.
    const float badDeltas[] = {-FrameDelta, platform::BitCast<float>(QuietNaNBits),
                               platform::BitCast<float>(InfinityBits)};
    for (const float bad : badDeltas) {
        PlumeBatchTickArgs args;
        args.deltaTime = bad;
        CHECK(batch->Tick(args).Error() == ErrorCode::InvalidArgument);
        args.deltaTime = FrameDelta;
        args.worldDeltaTime = bad;
        CHECK(batch->Tick(args).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(batch->PendingCount() == 2);
    CHECK(first->Age() == 0.0f);
    Tick(*batch, FrameDelta, time);
    CHECK(batch->IsDisabled());
    CHECK(batch->RunningCount() == 0);
    CHECK(batch->TickCount() == 0);
    CHECK(batch->InstanceData().CurrentData()->InstanceCount() == 0);
    for (PlumeSystemInstance* instance : {first, second}) {
        CHECK(instance->ActualExecutionState() == PlumeExecutionState::Disabled);
        CHECK(instance->RequestedExecutionState() == PlumeExecutionState::Complete);
        CHECK(instance->State() == PlumeSystemInstanceState::None);
        CHECK(instance->Emitter(0).ExecutionState() == PlumeExecutionState::Complete);
    }

    CHECK(logs.Count(DisabledTemplate) == 1);
    Tick(*batch, FrameDelta, time);
    CHECK(logs.Count(DisabledTemplate) == 1);
    CHECK(batch->AddInstance({}, stream).Error() == ErrorCode::WrongContext);
    CHECK(static_cast<bool>(batch->RemoveInstance(first)));
    CHECK(static_cast<bool>(batch->RemoveInstance(second)));
}

// 완료 차례: 앞 행부터 보고 끝난 자리로 마지막 행을 옮겨 같은 번호로 다시 본다(UE
// FinalizeTick_GameThread). [A, B, C, D]에서 A·B가 끝나면 [D, C]이고 옮겨 온 인스턴스의 행 번호도
// 바뀐다(그 뒤 RemoveInstance가 맞는 행을 지운다). 시스템 실행 상태 열이 없으면 모든 인스턴스가
// Disabled로 끝난다.
TEST(Plume_SystemBatchCompletionOrder) {
    PlumeCompiledSystemData data;
    MakeSystem(data);
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instances[4] = {};
    for (int32 index = 0; index < 4; ++index) {
        instances[index] = Add(*batch, stream, index * OffsetStep);
    }

    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    const auto complete = static_cast<int32>(PlumeExecutionState::Complete);
    REQUIRE(static_cast<bool>(instances[0]->Users().SetInt("User.State", complete)));
    REQUIRE(static_cast<bool>(instances[1]->Users().SetInt("User.State", complete)));
    Tick(*batch, FrameDelta, time);
    REQUIRE(batch->RunningCount() == 2);
    CHECK(batch->Running(0) == instances[3]);
    CHECK(batch->Running(1) == instances[2]);
    CHECK(IntAt(*batch, TagInt, 0) == PlumeSeedWithOffset(SystemSeed, 3 * OffsetStep));
    CHECK(IntAt(*batch, TagInt, 1) == PlumeSeedWithOffset(SystemSeed, 2 * OffsetStep));
    CHECK(instances[0]->State() == PlumeSystemInstanceState::None);
    CHECK(instances[1]->RequestedExecutionState() == PlumeExecutionState::Complete);
    REQUIRE(static_cast<bool>(batch->RemoveInstance(instances[3])));
    REQUIRE(batch->RunningCount() == 1);
    CHECK(batch->Running(0) == instances[2]);
    CHECK(IntAt(*batch, TagInt, 0) == PlumeSeedWithOffset(SystemSeed, 2 * OffsetStep));
    Tick(*batch, FrameDelta, time);
    CHECK(IntAt(*batch, FramesInt, 0) == 3);

    HandOptions stateless;
    stateless.systemStateColumn = PlumeNoControlColumn;
    PlumeCompiledSystemData statelessData;
    MakeSystem(statelessData, stateless);
    HandSettings statelessHand(statelessData);
    UniquePtr<PlumeSystemBatch> statelessBatch = MakeBatch(statelessHand.settings);
    PlumeSystemInstance* lone = Add(*statelessBatch, stream, 0);
    Tick(*statelessBatch, FrameDelta, time);
    CHECK(statelessBatch->RunningCount() == 0);
    CHECK(lone->ActualExecutionState() == PlumeExecutionState::Disabled);
    CHECK(lone->State() == PlumeSystemInstanceState::None);
    CHECK(lone->Emitter(0).ExecutionState() == PlumeExecutionState::Complete);
    CHECK(!statelessBatch->IsDisabled());
}

// 매개변수 열: half 성분 CorruptData, 열 포인터·행 수, 입력만 있는 바인딩.
TEST(Plume_ParameterColumns) {
    PlumeDataSetLayout half;
    REQUIRE(static_cast<bool>(half.AddVariable("User.Size", PlumeTypes::Half)));
    PlumeParameterColumns columns;
    CHECK(columns.Init(half).Error() == ErrorCode::CorruptData);

    PlumeDataSetLayout layout;
    REQUIRE(static_cast<bool>(layout.AddVariable("User.Speed", PlumeTypes::Vec2)));
    REQUIRE(static_cast<bool>(layout.AddVariable("User.Count", PlumeTypes::Int)));
    REQUIRE(static_cast<bool>(columns.Init(layout)));
    REQUIRE(static_cast<bool>(columns.Resize(3)));
    CHECK(columns.RowCount() == 3);
    REQUIRE(columns.FloatColumns().Size() == 2);
    REQUIRE(columns.Int32Columns().Size() == 1);
    for (usize row = 0; row < 3; ++row) {
        columns.FloatColumns()[1][row] = static_cast<float>(row) + 0.5f;
        columns.Int32Columns()[0][row] = static_cast<int32>(row) * 7;
    }

    const PlumeVmDataSetBinding binding = columns.Binding(1);
    CHECK(binding.inputOffset == 1);
    CHECK(binding.inputRowCount == 3);
    CHECK(binding.inputFloat.Size() == 2);
    CHECK(binding.inputFloat[1][2] == 2.5f);
    CHECK(binding.inputInt32[0][1] == 7);
    CHECK(binding.outputFloat.IsEmpty());
    CHECK(binding.inputHalf.IsEmpty());
    REQUIRE(static_cast<bool>(columns.Resize(5)));
    CHECK(columns.Binding(0).inputRowCount == 5);
}

} // namespace plume_system_batch_tests_file
