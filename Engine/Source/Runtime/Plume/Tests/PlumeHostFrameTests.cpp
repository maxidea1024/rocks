#include <PlumeTestFixtures/PlumeHostTimeSupport.h>

#include <Core/Diagnostics/LogSystem.h>
#include <Plume/PlumeBatchTickArgs.h>
#include <Plume/PlumeResetMode.h>
#include <Plume/PlumeSimSeeds.h>
#include <Plume/PlumeSimTarget.h>
#include <Plume/PlumeSimulationHost.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>
#include <TestSupport/Test.h>

// PU5h1 호스트 무리 tick·인스턴스 옮기기·인스턴스 setter 시험이다(Docs/Design/Plume/
// 08-Simulation/08.22-Pu5hWorldAndComponent.ko.md 8.22.2절). 무리 tick이 Tick과 bit로 같음, 열린
// 프레임 계약, 무리 사이·처리기 안에서 더한 묶음, 옮기기 뒤 상태 보존과 원래 묶음 제거, setter가
// 다음 재설정부터 쓰임을 본다.
namespace plume_host_frame_tests_file {

using namespace rocks;
using namespace rocks::plume_host_time_test;

constexpr int32 CompareFrames = 6;
constexpr int32 WarmFrames = 2;
constexpr uint32 EarlyGroup = 0;
constexpr uint32 LateGroup = 2;
constexpr uint32 UnusedGroup = 3;
constexpr int32 NewSeedOffset = 7;
constexpr int32 LaterSeedOffset = -11;
constexpr int32 EmitterSeed = 1234;
constexpr int32 TooSmallWarmupCount = -2;
constexpr usize BatchCount = 2;
constexpr usize InstancesPerBatch = 2;
constexpr usize InstanceCount = BatchCount * InstancesPerBatch;
constexpr usize HandlerResultCount = 3;
// 고정 틱 간격(프레임 dt의 0.4배 — 프레임마다 substep 수가 0·1·2로 바뀐다).
constexpr float FixedTickFraction = 0.4f;

PlumeBatchTickArgs DirectArgs(float deltaTime) noexcept {
    PlumeBatchTickArgs args;
    args.worldDeltaTime = deltaTime;
    args.deltaTime = deltaTime;
    return args;
}

// 묶음 둘(무리 EarlyGroup·LateGroup)에 인스턴스 둘씩이다. lateFixedTick이면 늦은 묶음은 고정
// 틱(substep)으로 돈다.
struct GroupedHost {
    explicit GroupedHost(const PlumeCompiledSystemData& data, bool lateFixedTick = false) noexcept
        : hand(data), early(hand.settings), late(hand.settings) {
        early.tickGroup = EarlyGroup;
        late.tickGroup = LateGroup;
        if (lateFixedTick) {
            late.fixedTick = Step * FixedTickFraction;
        }

        batches[0] = AddHostSystem(host, early);
        batches[1] = AddHostSystem(host, late);
        for (usize batch = 0; batch < BatchCount; ++batch) {
            for (usize slot = 0; slot < InstancesPerBatch; ++slot) {
                instances[batch * InstancesPerBatch + slot] = AddSpawning(*batches[batch]);
            }
        }
    }

    HandSettings hand;
    PlumeSystemSimSettings early;
    PlumeSystemSimSettings late;
    PlumeSimulationHost host;
    PlumeSystemBatch* batches[BatchCount] = {};
    PlumeSystemInstance* instances[InstanceCount] = {};
};

// 같은 프레임 수를 한쪽은 Tick으로, 다른 쪽은 무리 tick(쓰지 않는 무리 포함)으로 돈다.
void RunBoth(GroupedHost& ticked, GroupedHost& grouped) noexcept {
    for (int32 frame = 0; frame < CompareFrames; ++frame) {
        Need(static_cast<bool>(ticked.host.Tick(Step)), "Plume frame test Tick failed");
        Need(static_cast<bool>(grouped.host.BeginFrame(Step)), "Plume frame test BeginFrame");
        Need(static_cast<bool>(grouped.host.TickGroup(UnusedGroup)), "Plume frame test group");
        Need(static_cast<bool>(grouped.host.TickGroup(EarlyGroup)), "Plume frame test group");
        Need(static_cast<bool>(grouped.host.TickGroup(LateGroup)), "Plume frame test group");
        Need(static_cast<bool>(grouped.host.EndFrame()), "Plume frame test EndFrame");
    }
}

// 같은 결과(8.22.2절): 묶음 집합이 같으면 무리 tick이 Tick과 묶음마다 같은 인자를 받아 인스턴스
// 결과가 bit까지 같다. 쓰지 않는 무리를 돌아도 아무 묶음도 돌지 않는다.
TEST(Plume_HostGroupTickMatchesTick) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    GroupedHost ticked(data);
    GroupedHost grouped(data);
    RunBoth(ticked, grouped);
    CHECK(Bits(ticked.host.Time()) == Bits(grouped.host.Time()));
    CHECK(Bits(ticked.host.RealTime()) == Bits(grouped.host.RealTime()));
    for (usize index = 0; index < InstanceCount; ++index) {
        CHECK(grouped.instances[index]->TickCount() == CompareFrames);
        CHECK(grouped.instances[index]->Emitter(0).NumParticles() > 0);
        CHECK(SameInstance(*ticked.instances[index], *grouped.instances[index]));
    }

    for (usize batch = 0; batch < BatchCount; ++batch) {
        CHECK(ticked.batches[batch]->TickCount() == grouped.batches[batch]->TickCount());
        CHECK(grouped.batches[batch]->TickGroup() == (batch == 0 ? EarlyGroup : LateGroup));
    }
}

// 고정 틱 묶음(묶음 안 substep — 8.20.2절)도 무리 tick과 Tick이 bit로 같다(budget 누적이 같다).
TEST(Plume_HostGroupTickMatchesTickFixed) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    GroupedHost ticked(data, true);
    GroupedHost grouped(data, true);
    RunBoth(ticked, grouped);
    for (usize index = 0; index < InstanceCount; ++index) {
        CHECK(SameInstance(*ticked.instances[index], *grouped.instances[index]));
    }

    CHECK(grouped.batches[1]->FixedTick().HasValue());
    CHECK(ticked.batches[1]->TickCount() == grouped.batches[1]->TickCount());
    // 프레임 dt보다 작은 간격이라 substep이 프레임 수보다 많다.
    CHECK(grouped.batches[1]->TickCount() > static_cast<uint32>(CompareFrames));
}

// 무리 사이에는 solo API를 부를 수 있다: solo로 옮긴 인스턴스는 ManualTick이 돌리고 남은 무리
// tick은 돌리지 않는다.
TEST(Plume_HostFrameSoloBetweenGroups) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    GroupedHost grouped(data);
    PlumeSimulationHost& host = grouped.host;
    PlumeSystemInstance* soloed = grouped.instances[InstancesPerBatch];
    PlumeSystemInstance* neighbor = grouped.instances[InstancesPerBatch + 1];
    REQUIRE(static_cast<bool>(host.BeginFrame(Step)));
    REQUIRE(static_cast<bool>(host.TickGroup(EarlyGroup)));
    REQUIRE(static_cast<bool>(host.SetSolo(*soloed, true)));
    REQUIRE(static_cast<bool>(host.ManualTick(*soloed, Step)));
    CHECK(soloed->TickCount() == 1);
    REQUIRE(static_cast<bool>(host.TickGroup(LateGroup)));
    REQUIRE(static_cast<bool>(host.EndFrame()));
    CHECK(soloed->TickCount() == 1);
    CHECK(neighbor->TickCount() == 1);
    REQUIRE(static_cast<bool>(host.SetSolo(*soloed, false)));
    CHECK(soloed->Batch() == grouped.batches[1]);
}

// 열린 프레임 계약(8.22.2절): 프레임 없는 TickGroup·EndFrame, 겹친 BeginFrame, 같은 무리 두 번,
// 열린 프레임 중 호스트 Tick·묶음 직접 Tick은 WrongContext이고, 잘못된 dt는 InvalidArgument로
// 시간을 바꾸지 않는다.
TEST(Plume_HostFrameContract) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    GroupedHost grouped(data);
    PlumeSimulationHost& host = grouped.host;
    CHECK(host.TickGroup(EarlyGroup).Error() == ErrorCode::WrongContext);
    CHECK(host.EndFrame().Error() == ErrorCode::WrongContext);
    CHECK(host.BeginFrame(-Step).Error() == ErrorCode::InvalidArgument);
    CHECK(host.BeginFrame(platform::BitCast<float>(QuietNaNBits)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(host.Time() == 0.0f);
    CHECK(!host.IsFrameOpen());

    REQUIRE(static_cast<bool>(host.BeginFrame(Step)));
    CHECK(host.IsFrameOpen());
    CHECK(host.Time() == Step);
    CHECK(host.BeginFrame(Step).Error() == ErrorCode::WrongContext);
    CHECK(host.Tick(Step).Error() == ErrorCode::WrongContext);
    CHECK(grouped.batches[0]->Tick(DirectArgs(Step)).Error() == ErrorCode::WrongContext);
    REQUIRE(static_cast<bool>(host.TickGroup(EarlyGroup)));
    CHECK(host.TickGroup(EarlyGroup).Error() == ErrorCode::WrongContext);
    CHECK(grouped.batches[1]->Tick(DirectArgs(Step)).Error() == ErrorCode::WrongContext);
    CHECK(grouped.instances[0]->TickCount() == 1);
    CHECK(grouped.instances[2]->TickCount() == 0);
    REQUIRE(static_cast<bool>(host.EndFrame()));
    CHECK(!host.IsFrameOpen());
    CHECK(host.Time() == Step);

    // 닫은 뒤에는 Tick이 되고, 지난 프레임에 돌지 않은 무리도 다음 Tick에 돈다.
    REQUIRE(static_cast<bool>(host.Tick(Step)));
    CHECK(grouped.instances[0]->TickCount() == 2);
    CHECK(grouped.instances[2]->TickCount() == 1);
}

// 무리 사이에 더한 묶음은 그 무리가 아직 돌지 않았으면 이번 프레임에 돌고, 이미 돌았으면 다음
// 프레임부터 돈다.
TEST(Plume_HostFrameAddBetweenGroups) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    GroupedHost grouped(data);
    PlumeSimulationHost& host = grouped.host;
    REQUIRE(static_cast<bool>(host.BeginFrame(Step)));
    REQUIRE(static_cast<bool>(host.TickGroup(EarlyGroup)));
    PlumeSystemBatch* lateAdded = AddHostSystem(host, grouped.late);
    PlumeSystemBatch* earlyAdded = AddHostSystem(host, grouped.early);
    PlumeSystemInstance* lateInstance = AddSpawning(*lateAdded);
    PlumeSystemInstance* earlyInstance = AddSpawning(*earlyAdded);
    REQUIRE(static_cast<bool>(host.TickGroup(LateGroup)));
    REQUIRE(static_cast<bool>(host.EndFrame()));
    CHECK(lateInstance->TickCount() == 1);
    CHECK(earlyInstance->TickCount() == 0);

    REQUIRE(static_cast<bool>(host.BeginFrame(Step)));
    REQUIRE(static_cast<bool>(host.TickGroup(EarlyGroup)));
    REQUIRE(static_cast<bool>(host.TickGroup(LateGroup)));
    REQUIRE(static_cast<bool>(host.EndFrame()));
    CHECK(lateInstance->TickCount() == 2);
    CHECK(earlyInstance->TickCount() == 1);
}

// 무리 tick 안(완료 처리기)에서 더한 묶음은 아직 돌지 않은 무리라도 다음 프레임부터 돈다. 처리기
// 안의 TickGroup·EndFrame·MoveInstance는 WrongContext다.
TEST(Plume_HostFrameAddInsideHandler) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    GroupedHost grouped(data);
    PlumeSimulationHost& host = grouped.host;
    PlumeSystemInstance* finishing = grouped.instances[0];
    PlumeSystemInstance* added = nullptr;
    ErrorCode results[HandlerResultCount] = {ErrorCode::None, ErrorCode::None, ErrorCode::None};
    finishing->SetCompletionHandler(
        PlumeCompletionHandler::CreateLambda([&](PlumeSystemInstance& done, bool) noexcept {
            results[0] = host.TickGroup(LateGroup).Error();
            results[1] = host.EndFrame().Error();
            results[2] = host.MoveInstance(done, *grouped.batches[1]).Error();
            auto batch = host.AddSystem(grouped.late);
            if (batch) {
                auto instance = batch.Value()->AddInstance({});
                added = instance ? instance.Value() : nullptr;
            }
        }));
    SetUserState(*finishing, PlumeExecutionState::Complete);
    REQUIRE(static_cast<bool>(host.BeginFrame(Step)));
    REQUIRE(static_cast<bool>(host.TickGroup(EarlyGroup)));
    for (const ErrorCode result : results) {
        CHECK(result == ErrorCode::WrongContext);
    }

    REQUIRE(added != nullptr);
    REQUIRE(static_cast<bool>(host.TickGroup(LateGroup)));
    REQUIRE(static_cast<bool>(host.EndFrame()));
    CHECK(added->TickCount() == 0);
    CHECK(grouped.instances[InstancesPerBatch]->TickCount() == 1);

    REQUIRE(static_cast<bool>(host.BeginFrame(Step)));
    REQUIRE(static_cast<bool>(host.TickGroup(LateGroup)));
    REQUIRE(static_cast<bool>(host.EndFrame()));
    CHECK(added->TickCount() == 1);
}

// 옮기기(8.22.2절): 인스턴스 상태(나이·tick 수·입자·시드 offset)가 그대로이고, 원래 묶음을 지운
// 뒤에도 옮긴 인스턴스는 새 묶음 스크립트로 돈다.
TEST(Plume_HostMoveInstance) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    HandSettings hand(data);
    PlumeSimulationHost host;
    PlumeSystemBatch* source = AddHostSystem(host, hand.settings);
    PlumeSystemBatch* target = AddHostSystem(host, hand.settings);
    PlumeInstanceSimSettings instanceSettings;
    instanceSettings.randomSeedOffset = NewSeedOffset;
    PlumeSystemInstance* moving = AddSpawning(*source, instanceSettings);
    PlumeSystemInstance* staying = AddSpawning(*source);
    PlumeSystemInstance* resident = AddSpawning(*target);
    for (int32 frame = 0; frame < WarmFrames; ++frame) {
        REQUIRE(static_cast<bool>(host.Tick(Step)));
    }

    const float age = moving->Age();
    const int32 count = moving->Emitter(0).NumParticles();
    const ParticleBuffer* particles = moving->Emitter(0).Particles().CurrentData();
    REQUIRE(count > 0);
    REQUIRE(static_cast<bool>(host.MoveInstance(*moving, *target)));
    CHECK(moving->Batch() == target);
    CHECK(Bits(moving->Age()) == Bits(age));
    CHECK(moving->TickCount() == WarmFrames);
    CHECK(moving->RandomSeedOffset() == NewSeedOffset);
    CHECK(moving->Emitter(0).NumParticles() == count);
    CHECK(moving->Emitter(0).Particles().CurrentData() == particles);
    CHECK(moving->State() == PlumeSystemInstanceState::Running);
    CHECK(source->RunningCount() == 1);
    CHECK(source->Running(0) == staying);
    REQUIRE(target->RunningCount() == 2);
    CHECK(target->Running(0) == resident);
    CHECK(target->Running(1) == moving);
    // 이미 그 묶음이면 아무것도 하지 않는다.
    REQUIRE(static_cast<bool>(host.MoveInstance(*moving, *target)));
    CHECK(moving->Batch() == target);

    REQUIRE(static_cast<bool>(host.RemoveSystem(source)));
    REQUIRE(static_cast<bool>(host.Tick(Step)));
    CHECK(moving->TickCount() == WarmFrames + 1);
    CHECK(moving->Emitter(0).NumParticles() > count);
    CHECK(resident->TickCount() == WarmFrames + 1);
}

// 옮기기 오류: 다른 컴파일 결과·다른 호스트·solo 인스턴스·solo 대상은 InvalidArgument이고
// 아무것도 바꾸지 않는다.
TEST(Plume_HostMoveInstanceErrors) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    PlumeCompiledSystemData otherData;
    MakeSystem(otherData, HostOptions());
    HandSettings hand(data);
    HandSettings otherHand(otherData);
    PlumeSimulationHost host;
    PlumeSimulationHost otherHost;
    PlumeSystemBatch* source = AddHostSystem(host, hand.settings);
    PlumeSystemBatch* other = AddHostSystem(host, otherHand.settings);
    PlumeSystemBatch* foreign = AddHostSystem(otherHost, hand.settings);
    PlumeSystemInstance* instance = AddSpawning(*source);
    PlumeSystemInstance* soloed = AddSpawning(*source);
    REQUIRE(static_cast<bool>(host.Tick(Step)));

    CHECK(host.MoveInstance(*instance, *other).Error() == ErrorCode::InvalidArgument);
    CHECK(host.MoveInstance(*instance, *foreign).Error() == ErrorCode::InvalidArgument);
    CHECK(otherHost.MoveInstance(*instance, *foreign).Error() == ErrorCode::InvalidArgument);
    REQUIRE(static_cast<bool>(host.SetSolo(*soloed, true)));
    CHECK(host.MoveInstance(*soloed, *source).Error() == ErrorCode::InvalidArgument);
    CHECK(host.MoveInstance(*instance, *soloed->Batch()).Error() == ErrorCode::InvalidArgument);
    CHECK(instance->Batch() == source);
    CHECK(source->RunningCount() == 1);
    CHECK(other->RunningCount() == 0);
    CHECK(foreign->RunningCount() == 0);
}

// 옮기기 오류(꺼진 묶음): 꺼진 묶음에서 옮기기는 WrongContext이고, 꺼진 묶음으로 옮긴 인스턴스는
// Disabled가 되어 완료 알림을 받는다. 이미터 스크립트 유무가 다르면(GPU 이미터는 꺼져 스크립트가
// 없다) InvalidArgument다.
TEST(Plume_HostMoveInstanceDisabled) {
    PlumeCompiledSystemData data;
    HandOptions options = HostOptions();
    options.updateFault = ScriptFault::DropRows; // 시스템 갱신 실행이 실패해 묶음이 꺼진다
    MakeSystem(data, options);
    HandSettings hand(data);
    HandSettings gpuHand(data);
    gpuHand.emitters[0].simTarget = PlumeSimTarget::Gpu;
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeSimulationHost host;
    PlumeSystemSimSettings broken = hand.settings;
    broken.tickGroup = EarlyGroup;
    PlumeSystemSimSettings waiting = hand.settings;
    waiting.tickGroup = LateGroup;
    PlumeSystemBatch* disabled = AddHostSystem(host, broken);
    PlumeSystemBatch* fresh = AddHostSystem(host, waiting);
    // GPU 묶음은 돌지 않는 무리에 둔다(꺼진 묶음 로그를 하나로).
    PlumeSystemSimSettings idle = gpuHand.settings;
    idle.tickGroup = UnusedGroup;
    PlumeSystemBatch* gpu = AddHostSystem(host, idle);
    PlumeSystemInstance* stuck = AddSpawning(*disabled);
    PlumeSystemInstance* arriving = AddSpawning(*fresh);
    int32 completions = 0;
    arriving->SetCompletionHandler(PlumeCompletionHandler::CreateLambda(
        [&](PlumeSystemInstance&, bool) noexcept { ++completions; }));
    REQUIRE(static_cast<bool>(host.BeginFrame(Step)));
    REQUIRE(static_cast<bool>(host.TickGroup(EarlyGroup)));
    REQUIRE(static_cast<bool>(host.EndFrame()));
    REQUIRE(disabled->IsDisabled());
    REQUIRE(!fresh->IsDisabled());

    CHECK(host.MoveInstance(*stuck, *fresh).Error() == ErrorCode::WrongContext);
    CHECK(stuck->Batch() == disabled);
    CHECK(host.MoveInstance(*arriving, *gpu).Error() == ErrorCode::InvalidArgument);
    CHECK(arriving->Batch() == fresh);
    REQUIRE(static_cast<bool>(host.MoveInstance(*arriving, *disabled)));
    CHECK(arriving->Batch() == disabled);
    CHECK(arriving->ActualExecutionState() == PlumeExecutionState::Disabled);
    CHECK(arriving->State() == PlumeSystemInstanceState::None);
    CHECK(completions == 1);
    CHECK(logs.Count(DisabledTemplate) == 1);
    // 두 묶음이 같은 컴파일 결과를 써야 옮기기 검사에 닿으므로 GPU 묶음의 이미터는 kernel 없는
    // 결과와 Gpu 설정의 어긋남으로 꺼진다(08.27.4절 — 스크립트가 없는 것은 같다).
    CHECK(logs.Count(GpuMismatchTemplate) == 1);
    CHECK(logs.Count(GpuTemplate) == 0);
}

// setter(8.22.2절): 시드 offset은 바로 바꾸고(시스템 시드는 다음 모으기, 이미터 시드는 다음 재설정
// — ResetSystem·ReInit 모두), warmup override는 다음 재설정부터 쓴다. warmup 값이 틀리면
// InvalidArgument로 앞 값을 그대로 둔다.
TEST(Plume_InstanceSetters) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    HandSettings hand(data);
    hand.emitters[0].randomSeed = EmitterSeed;
    PlumeSimulationHost host;
    PlumeSystemBatch* batch = AddHostSystem(host, hand.settings);
    PlumeSystemInstance* instance = AddSpawning(*batch);
    REQUIRE(static_cast<bool>(host.Tick(Step)));
    REQUIRE(static_cast<bool>(instance->SetWarmupOverride(WarmupTicks, Step)));
    CHECK(instance->SetWarmupOverride(TooSmallWarmupCount, Step).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(
        instance->SetWarmupOverride(WarmupTicks, platform::BitCast<float>(QuietNaNBits)).Error() ==
        ErrorCode::InvalidArgument);
    // 지금 실행에는 영향이 없다(warmup은 재설정 때만 돈다).
    CHECK(instance->Emitter(0).NumParticles() == SpawnPerStep);
    // 앞의 맞는 값이 남았다: 재설정이 WarmupTicks step warmup을 돈다.
    REQUIRE(static_cast<bool>(instance->Activate(PlumeResetMode::ReInit)));
    CHECK(instance->Emitter(0).NumParticles() == WarmupTicks * SpawnPerStep);
    CHECK(instance->Age() == 0.0f);
    CHECK(instance->TickCount() == 0);
    CHECK(instance->Emitter(0).Frame().randomSeed == PlumeSeedWithOffset(EmitterSeed, 0));

    // 시드 offset: 바로 바뀌고 시스템 시드는 다음 모으기부터 쓴다.
    instance->SetRandomSeedOffset(NewSeedOffset);
    CHECK(instance->RandomSeedOffset() == NewSeedOffset);
    CHECK(instance->Emitter(0).Frame().randomSeed == PlumeSeedWithOffset(EmitterSeed, 0));
    REQUIRE(static_cast<bool>(host.Tick(Step)));
    CHECK(instance->Frame().systemRandomSeed ==
          PlumeSeedWithOffset(instance->RandomSeed(), NewSeedOffset));
    // 이미터 시드는 재설정마다 다시 정한다(ResetSystem도 — UE ResetSimulation).
    REQUIRE(static_cast<bool>(instance->Activate(PlumeResetMode::ResetSystem)));
    CHECK(instance->Emitter(0).Frame().randomSeed ==
          PlumeSeedWithOffset(EmitterSeed, NewSeedOffset));
    instance->SetRandomSeedOffset(LaterSeedOffset);
    REQUIRE(static_cast<bool>(instance->Activate(PlumeResetMode::ReInit)));
    CHECK(instance->Emitter(0).Frame().randomSeed ==
          PlumeSeedWithOffset(EmitterSeed, LaterSeedOffset));
}

} // namespace plume_host_frame_tests_file
