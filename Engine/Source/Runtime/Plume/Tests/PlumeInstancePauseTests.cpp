#include <PlumeTestFixtures/PlumeHandSystem.h>

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Math/RandomStream.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/ParticleSet.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumeResetMode.h>
#include <Plume/PlumeSimSeeds.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>
#include <TestSupport/Test.h>

// PU5c2 인스턴스 일시정지 시험이다(Docs/Design/Plume/08-Simulation/
// 08.17-Pu5cInstanceStateMachine.ko.md 8.17.7·8.17.9절). 손으로 조립한
// 시스템(PlumeHandSystem.h)으로 Running ↔ Paused(행을 일시정지 셋으로 옮김)·PendingSpawn ↔
// PendingSpawnPaused, 일시정지 동안 행· 나이·입자 그대로, Engine.NumSystemInstances, 일시정지 중
// 완료·재설정·제거·Disabled 요청, 행 옮기기 실패, 일시정지 프레임을 뺀 결과 = 일시정지 없이 돈
// 결과(bit)를 본다.
namespace plume_instance_pause_tests_file {

using namespace rocks;
using namespace plume_hand_test;

constexpr int32 SpawnPerFrame = 2;
constexpr int32 WarmFrames = 3;
constexpr int32 PausedFrames = 4;
constexpr int32 TailFrames = 3;
constexpr const char* NoInstanceBufferTemplate =
    "System batch could not prepare empty instance rows ({Error}); it keeps no instance buffer";

HandOptions SpawningOptions() noexcept {
    HandOptions options;
    options.spawnInfo = true;
    return options;
}

void SetInt(PlumeSystemInstance& instance, StringView name, int32 value) noexcept {
    Need(static_cast<bool>(instance.Users().SetInt(name, value)), "Plume pause user value");
}

int32 PausedIntAt(const PlumeSystemBatch& batch, uint16 component, usize row) noexcept {
    return batch.PausedData().CurrentData()->Int32Component(component)[row];
}

// 인스턴스 행(모든 열)과 이미터 입자(모든 열)의 bit를 늘어놓는다.
void Snapshot(const PlumeSystemBatch& batch, const PlumeSystemInstance& instance, usize row,
              Array<uint32>& out) noexcept {
    const ParticleBuffer& rows = *batch.InstanceData().CurrentData();
    const PlumeDataSetLayout& layout = batch.Compiled().instanceLayout;
    for (uint32 component = 0; component < layout.FloatComponentCount(); ++component) {
        Need(static_cast<bool>(out.TryPushBack(Bits(rows.FloatComponent(component)[row]))),
             "snapshot");
    }

    for (uint32 component = 0; component < layout.Int32ComponentCount(); ++component) {
        Need(static_cast<bool>(
                 out.TryPushBack(static_cast<uint32>(rows.Int32Component(component)[row]))),
             "snapshot");
    }

    const PlumeEmitterInstance& emitter = instance.Emitter(0);
    const ParticleBuffer* particles = emitter.Particles().CurrentData();
    Need(particles != nullptr, "Plume pause test has no particle buffer");
    const int32 count = particles->InstanceCount();
    Need(static_cast<bool>(out.TryPushBack(static_cast<uint32>(count))), "snapshot");
    Need(static_cast<bool>(
             out.TryPushBack(static_cast<uint32>(emitter.Frame().totalSpawnedParticles))),
         "snapshot");
    Need(static_cast<bool>(out.TryPushBack(Bits(emitter.Frame().age))), "snapshot");
    for (uint16 component = 0; component < ParticleFloats; ++component) {
        for (int32 particle = 0; particle < count; ++particle) {
            Need(static_cast<bool>(out.TryPushBack(
                     Bits(particles->FloatComponent(component)[static_cast<usize>(particle)]))),
                 "snapshot");
        }
    }

    for (uint16 component = 0; component < ParticleInts; ++component) {
        for (int32 particle = 0; particle < count; ++particle) {
            Need(static_cast<bool>(out.TryPushBack(static_cast<uint32>(
                     particles->Int32Component(component)[static_cast<usize>(particle)]))),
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

// Running ↔ Paused: 일시정지하면 행이 일시정지 셋 끝으로 가고(본 셋은 마지막 행이 그 자리로),
// 일시정지 동안 tick해도 나이·tick 수·이미터·입자·행 값이 그대로이고 Engine.NumSystemInstances에
// 세지 않는다. 풀면 본 셋 끝으로 돌아와 이어서 돈다. 같은 값·None은 아무것도 하지 않는다.
TEST(Plume_InstancePauseRunning) {
    PlumeCompiledSystemData data;
    MakeSystem(data, SpawningOptions());
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* paused = Add(*batch, stream, 0);
    PlumeSystemInstance* other = Add(*batch, stream, OffsetStep);
    SetInt(*paused, "User.SpawnCount", SpawnPerFrame);
    float time = 0.0f;
    for (int32 frame = 0; frame < WarmFrames; ++frame) {
        Tick(*batch, FrameDelta, time);
    }

    const int32 frames = IntAt(*batch, FramesInt, 0);
    const float age = paused->Age();
    const int32 ticks = paused->TickCount();
    const PlumeEmitterInstance& emitter = paused->Emitter(0);
    const int32 particles = emitter.NumParticles();
    const uint32 emitterTicks = emitter.TickCount();
    REQUIRE(particles > 0);
    CHECK(!paused->IsPaused());

    REQUIRE(static_cast<bool>(paused->SetPaused(true)));
    CHECK(paused->IsPaused());
    CHECK(paused->State() == PlumeSystemInstanceState::Paused);
    CHECK(batch->PausedCount() == 1);
    REQUIRE(batch->RunningCount() == 1);
    CHECK(batch->Running(0) == other);
    CHECK(IntAt(*batch, TagInt, 0) == PlumeSeedWithOffset(SystemSeed, OffsetStep));
    REQUIRE(batch->PausedData().CurrentData()->InstanceCount() == 1);
    CHECK(PausedIntAt(*batch, FramesInt, 0) == frames);
    CHECK(PausedIntAt(*batch, TagInt, 0) == SystemSeed);
    REQUIRE(static_cast<bool>(paused->SetPaused(true)));
    CHECK(batch->PausedCount() == 1);

    for (int32 frame = 0; frame < PausedFrames; ++frame) {
        Tick(*batch, FrameDelta, time);
    }

    CHECK(paused->Age() == age);
    CHECK(paused->TickCount() == ticks);
    CHECK(emitter.NumParticles() == particles);
    CHECK(emitter.TickCount() == emitterTicks);
    CHECK(PausedIntAt(*batch, FramesInt, 0) == frames);
    // 남은 인스턴스 하나만 센다(Engine.NumSystemInstances = 묶음 Running 수).
    CHECK(IntAt(*batch, CountInt, 0) == 1);
    CHECK(other->TickCount() == WarmFrames + PausedFrames);

    REQUIRE(static_cast<bool>(paused->SetPaused(false)));
    CHECK(!paused->IsPaused());
    CHECK(paused->State() == PlumeSystemInstanceState::Running);
    CHECK(batch->PausedCount() == 0);
    CHECK(batch->PausedData().CurrentData()->InstanceCount() == 0);
    REQUIRE(batch->RunningCount() == 2);
    CHECK(batch->Running(1) == paused);
    CHECK(IntAt(*batch, FramesInt, 1) == frames);
    CHECK(IntAt(*batch, TagInt, 1) == SystemSeed);
    Tick(*batch, FrameDelta, time);
    CHECK(paused->TickCount() == ticks + 1);
    CHECK(IntAt(*batch, FramesInt, 1) == frames + 1);
    CHECK(IntAt(*batch, CountInt, 1) == 2);
    CHECK(emitter.TickCount() == emitterTicks + 1);

    PlumeSystemInstance* idle = Add(*batch, stream, 2 * OffsetStep);
    idle->Deactivate(true);
    REQUIRE(idle->State() == PlumeSystemInstanceState::None);
    REQUIRE(static_cast<bool>(idle->SetPaused(true)));
    CHECK(!idle->IsPaused());
    CHECK(idle->State() == PlumeSystemInstanceState::None);
}

// PendingSpawn ↔ PendingSpawnPaused: 일시정지한 새 인스턴스는 생성하지 않고, 풀면 대기 목록 끝에서
// 다음 Tick에 생성한다.
TEST(Plume_InstancePausePending) {
    PlumeCompiledSystemData data;
    MakeSystem(data);
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* first = Add(*batch, stream, 0);
    PlumeSystemInstance* second = Add(*batch, stream, OffsetStep);
    REQUIRE(static_cast<bool>(first->SetPaused(true)));
    CHECK(first->State() == PlumeSystemInstanceState::PendingSpawnPaused);
    CHECK(first->IsPaused());
    CHECK(batch->PendingCount() == 1);
    CHECK(batch->PausedCount() == 1);
    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    REQUIRE(batch->RunningCount() == 1);
    CHECK(batch->Running(0) == second);
    CHECK(first->TickCount() == 0);
    CHECK(first->State() == PlumeSystemInstanceState::PendingSpawnPaused);

    REQUIRE(static_cast<bool>(first->SetPaused(false)));
    CHECK(first->State() == PlumeSystemInstanceState::PendingSpawn);
    CHECK(batch->PendingCount() == 1);
    CHECK(batch->PausedCount() == 0);
    Tick(*batch, FrameDelta, time);
    REQUIRE(batch->RunningCount() == 2);
    CHECK(batch->Running(1) == first);
    CHECK(first->TickCount() == 1);
    CHECK(IntAt(*batch, TagInt, 1) == SystemSeed);
}

// 일시정지 중 완료·재설정·제거(8.17.7절): 스크립트 완료는 일시정지 동안 생기지 않는다(돌지 않음).
// Deactivate(true)는 일시정지 셋 행을 지우고 완료(알림 참), Activate는 풀고 다시 PendingSpawn,
// Disabled 요청은 알리지 않고 빼며, RemoveInstance도 일시정지 셋 행을 지운다(남은 행 번호가
// 바뀐다).
TEST(Plume_InstancePausedLifecycle) {
    PlumeCompiledSystemData data;
    MakeSystem(data);
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instances[4] = {};
    int32 calls[4] = {};
    for (int32 index = 0; index < 4; ++index) {
        instances[index] = Add(*batch, stream, index * OffsetStep);
        int32* count = &calls[index];
        instances[index]->SetCompletionHandler(PlumeCompletionHandler::CreateLambda(
            [count](PlumeSystemInstance&, bool external) noexcept {
                *count += external ? 1 : 100;
            }));
    }

    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    for (PlumeSystemInstance* instance : instances) {
        REQUIRE(static_cast<bool>(instance->SetPaused(true)));
    }

    REQUIRE(batch->PausedCount() == 4);
    CHECK(batch->RunningCount() == 0);
    CHECK(batch->PausedData().CurrentData()->InstanceCount() == 4);

    SetInt(*instances[0], "User.State", static_cast<int32>(PlumeExecutionState::Complete));
    Tick(*batch, FrameDelta, time);
    CHECK(instances[0]->State() == PlumeSystemInstanceState::Paused);
    CHECK(calls[0] == 0);

    instances[1]->Deactivate(true);
    CHECK(instances[1]->State() == PlumeSystemInstanceState::None);
    CHECK(instances[1]->ActualExecutionState() == PlumeExecutionState::Complete);
    CHECK(calls[1] == 1);
    CHECK(batch->PausedCount() == 3);

    REQUIRE(static_cast<bool>(instances[2]->Activate(PlumeResetMode::ResetSystem)));
    CHECK(instances[2]->State() == PlumeSystemInstanceState::PendingSpawn);
    CHECK(!instances[2]->IsPaused());
    CHECK(batch->PausedCount() == 2);

    instances[3]->SetRequestedExecutionState(PlumeExecutionState::Disabled);
    CHECK(instances[3]->State() == PlumeSystemInstanceState::None);
    CHECK(instances[3]->ActualExecutionState() == PlumeExecutionState::Disabled);
    CHECK(calls[3] == 0);
    CHECK(batch->PausedCount() == 1);
    CHECK(batch->PausedData().CurrentData()->InstanceCount() == 1);
    CHECK(PausedIntAt(*batch, TagInt, 0) == SystemSeed);

    // 풀면 스크립트가 Complete를 써서 끝난다(알림 거짓).
    REQUIRE(static_cast<bool>(instances[0]->SetPaused(false)));
    Tick(*batch, FrameDelta, time);
    CHECK(instances[0]->State() == PlumeSystemInstanceState::None);
    CHECK(calls[0] == 100);

    // 일시정지 셋 행 지우기: [A, B]에서 A를 지우면 B가 0행으로 온다.
    PlumeSystemInstance* left = Add(*batch, stream, 5 * OffsetStep);
    PlumeSystemInstance* right = Add(*batch, stream, 6 * OffsetStep);
    Tick(*batch, FrameDelta, time);
    REQUIRE(static_cast<bool>(left->SetPaused(true)));
    REQUIRE(static_cast<bool>(right->SetPaused(true)));
    REQUIRE(static_cast<bool>(batch->RemoveInstance(left)));
    REQUIRE(batch->PausedData().CurrentData()->InstanceCount() == 1);
    CHECK(PausedIntAt(*batch, TagInt, 0) == PlumeSeedWithOffset(SystemSeed, 6 * OffsetStep));
    REQUIRE(static_cast<bool>(right->SetPaused(false)));
    CHECK(right->State() == PlumeSystemInstanceState::Running);
    CHECK(batch->PausedCount() == 0);
    PlumeSystemInstance* pending = Add(*batch, stream, 7 * OffsetStep);
    REQUIRE(static_cast<bool>(pending->SetPaused(true)));
    REQUIRE(static_cast<bool>(batch->RemoveInstance(pending)));
    CHECK(batch->PausedCount() == 0);
}

// 대기 목록 차례(UE RemoveFromInstanceList — RemoveAtSwap): [A, B, C]에서 A를 일시정지하면 [C, B]로
// 생성하고, 풀면 대기 목록 끝에 붙는다. 대기 일시정지 인스턴스의 Activate는 풀고 다시 대기,
// Deactivate(true)는 완료(알림 참), Disabled 요청은 알리지 않고 뺀다.
TEST(Plume_InstancePausePendingOrderAndLifecycle) {
    PlumeCompiledSystemData data;
    MakeSystem(data);
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* a = Add(*batch, stream, 0);
    PlumeSystemInstance* b = Add(*batch, stream, OffsetStep);
    PlumeSystemInstance* c = Add(*batch, stream, 2 * OffsetStep);
    REQUIRE(static_cast<bool>(a->SetPaused(true)));
    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    REQUIRE(batch->RunningCount() == 2);
    CHECK(batch->Running(0) == c);
    CHECK(batch->Running(1) == b);
    REQUIRE(static_cast<bool>(a->SetPaused(false)));
    Tick(*batch, FrameDelta, time);
    REQUIRE(batch->RunningCount() == 3);
    CHECK(batch->Running(2) == a);

    int32 calls[3] = {};
    PlumeSystemInstance* waiting[3] = {};
    for (int32 index = 0; index < 3; ++index) {
        waiting[index] = Add(*batch, stream, (3 + index) * OffsetStep);
        int32* count = &calls[index];
        waiting[index]->SetCompletionHandler(PlumeCompletionHandler::CreateLambda(
            [count](PlumeSystemInstance&, bool external) noexcept {
                *count += external ? 1 : 100;
            }));
        REQUIRE(static_cast<bool>(waiting[index]->SetPaused(true)));
    }

    REQUIRE(static_cast<bool>(waiting[0]->Activate(PlumeResetMode::ResetSystem)));
    CHECK(waiting[0]->State() == PlumeSystemInstanceState::PendingSpawn);
    CHECK(batch->PendingCount() == 1);
    waiting[1]->Deactivate(true);
    CHECK(waiting[1]->State() == PlumeSystemInstanceState::None);
    CHECK(waiting[1]->ActualExecutionState() == PlumeExecutionState::Complete);
    CHECK(calls[1] == 1);
    waiting[2]->SetRequestedExecutionState(PlumeExecutionState::Disabled);
    CHECK(waiting[2]->State() == PlumeSystemInstanceState::None);
    CHECK(waiting[2]->ActualExecutionState() == PlumeExecutionState::Disabled);
    CHECK(calls[2] == 0);
    CHECK(batch->PausedCount() == 0);
    Tick(*batch, FrameDelta, time);
    CHECK(waiting[0]->State() == PlumeSystemInstanceState::Running);
    CHECK(calls[0] == 0);
}

// 알림 안 일시정지: 완료한 인스턴스의 처리기가 다른 Running 인스턴스를 일시정지하고 다른 일시정지
// 인스턴스를 푼다(알림은 Tick이 상태를 다 바꾼 뒤라 행 차례가 맞다).
struct PauseContext {
    PlumeSystemInstance* toPause = nullptr;
    PlumeSystemInstance* toResume = nullptr;
    ErrorCode pauseError = ErrorCode::NotFound;
    ErrorCode resumeError = ErrorCode::NotFound;
};

TEST(Plume_InstancePauseInNotification) {
    PlumeCompiledSystemData data;
    MakeSystem(data);
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PauseContext context;
    PlumeSystemInstance* done = Add(*batch, stream, 0);
    context.toPause = Add(*batch, stream, OffsetStep);
    context.toResume = Add(*batch, stream, 2 * OffsetStep);
    done->SetCompletionHandler(
        PlumeCompletionHandler::CreateLambda([&context](PlumeSystemInstance&, bool) noexcept {
            context.pauseError = context.toPause->SetPaused(true).Error();
            context.resumeError = context.toResume->SetPaused(false).Error();
        }));
    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    REQUIRE(static_cast<bool>(context.toResume->SetPaused(true)));
    SetInt(*done, "User.State", static_cast<int32>(PlumeExecutionState::Complete));
    Tick(*batch, FrameDelta, time);
    CHECK(context.pauseError == ErrorCode::None);
    CHECK(context.resumeError == ErrorCode::None);
    CHECK(done->State() == PlumeSystemInstanceState::None);
    CHECK(context.toPause->State() == PlumeSystemInstanceState::Paused);
    CHECK(context.toResume->State() == PlumeSystemInstanceState::Running);
    REQUIRE(batch->RunningCount() == 1);
    CHECK(batch->Running(0) == context.toResume);
    CHECK(IntAt(*batch, TagInt, 0) == PlumeSeedWithOffset(SystemSeed, 2 * OffsetStep));
    REQUIRE(batch->PausedData().CurrentData()->InstanceCount() == 1);
    CHECK(PausedIntAt(*batch, TagInt, 0) == PlumeSeedWithOffset(SystemSeed, OffsetStep));
    Tick(*batch, FrameDelta, time);
    CHECK(IntAt(*batch, CountInt, 0) == 1);
}

// 일시정지 프레임을 뺀 결과 = 일시정지 없이 같은 tick 수를 돈 결과(bit — 손 조립 시스템
// 스크립트에는 난수가 없고, 일시정지 동안 묶음에 행이 없어 묶음 tick 수도 늘지 않는다). 입자
// 생성·갱신도 같다.
void RunPaused(bool pause, Array<uint32>& out, uint32& batchTicks) noexcept {
    PlumeCompiledSystemData data;
    MakeSystem(data, SpawningOptions());
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    SetInt(*instance, "User.SpawnCount", SpawnPerFrame);
    float time = 0.0f;
    for (int32 frame = 0; frame < WarmFrames; ++frame) {
        Tick(*batch, FrameDelta, time);
    }

    if (pause) {
        Need(static_cast<bool>(instance->SetPaused(true)), "pause");
        for (int32 frame = 0; frame < PausedFrames; ++frame) {
            Tick(*batch, FrameDelta, time);
        }

        Need(static_cast<bool>(instance->SetPaused(false)), "unpause");
    }

    for (int32 frame = 0; frame < TailFrames; ++frame) {
        Tick(*batch, FrameDelta, time);
    }

    Snapshot(*batch, *instance, 0, out);
    batchTicks = batch->TickCount();
}

TEST(Plume_InstancePauseMatchesUnpaused) {
    Array<uint32> paused(TestAllocator());
    Array<uint32> straight(TestAllocator());
    uint32 pausedTicks = 0;
    uint32 straightTicks = 0;
    RunPaused(true, paused, pausedTicks);
    RunPaused(false, straight, straightTicks);
    CHECK(pausedTicks == straightTicks);
    CHECK(SameBits(paused, straight));
}

// 행 옮기기 실패(8.17.7·8.17.8절): 읽는 쪽이 본 셋 버퍼를 모두 쥐면 풂(본 셋에 붙이기)은
// CapacityExceeded이고 상태는 그대로다. 일시정지(일시정지 셋에 붙인 뒤 본 셋에서 지우기)는 지우기가
// 실패해 묶음 Disabled(경고)이고 성공이다. 묶음 Disabled·알림 안에서 지운 인스턴스의 SetPaused도
// 본다.
TEST(Plume_InstancePauseRowFailures) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeCompiledSystemData data;
    MakeSystem(data);
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* paused = Add(*batch, stream, 0);
    PlumeSystemInstance* running = Add(*batch, stream, OffsetStep);
    int32 calls = 0;
    PlumeSystemInstance* both[] = {paused, running};
    for (PlumeSystemInstance* instance : both) {
        instance->SetCompletionHandler(PlumeCompletionHandler::CreateLambda(
            [&calls](PlumeSystemInstance&, bool) noexcept { ++calls; }));
    }

    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    REQUIRE(static_cast<bool>(paused->SetPaused(true)));
    ParticleBuffer* held[ParticleSet::MaxBuffers] = {};
    for (int32 index = 0; index < ParticleSet::MaxBuffers; ++index) {
        Tick(*batch, FrameDelta, time);
        REQUIRE(!batch->IsDisabled());
        held[index] = const_cast<ParticleBuffer*>(batch->InstanceData().CurrentData());
        held[index]->AddReadRef();
    }

    CHECK(paused->SetPaused(false).Error() == ErrorCode::CapacityExceeded);
    CHECK(paused->State() == PlumeSystemInstanceState::Paused);
    CHECK(batch->PausedCount() == 1);
    CHECK(batch->RunningCount() == 1);
    CHECK(batch->PausedData().CurrentData()->InstanceCount() == 1);
    CHECK(batch->InstanceData().CurrentData()->InstanceCount() == 1);
    CHECK(!batch->IsDisabled());
    // 대기 일시정지 인스턴스도 Disabled 마무리를 받는다(버퍼를 쓰지 않는다).
    PlumeSystemInstance* waiting = Add(*batch, stream, 2 * OffsetStep);
    waiting->SetCompletionHandler(PlumeCompletionHandler::CreateLambda(
        [&calls](PlumeSystemInstance&, bool) noexcept { ++calls; }));
    REQUIRE(static_cast<bool>(waiting->SetPaused(true)));
    REQUIRE(waiting->State() == PlumeSystemInstanceState::PendingSpawnPaused);

    REQUIRE(static_cast<bool>(running->SetPaused(true)));
    CHECK(batch->IsDisabled());
    CHECK(batch->RunningCount() == 0);
    CHECK(batch->PausedCount() == 0);
    CHECK(batch->PausedData().CurrentData()->InstanceCount() == 0);
    CHECK(paused->State() == PlumeSystemInstanceState::None);
    CHECK(running->State() == PlumeSystemInstanceState::None);
    CHECK(paused->ActualExecutionState() == PlumeExecutionState::Disabled);
    CHECK(waiting->State() == PlumeSystemInstanceState::None);
    CHECK(waiting->ActualExecutionState() == PlumeExecutionState::Disabled);
    CHECK(calls == 3);
    CHECK(logs.Count(DisabledTemplate) == 1);
    CHECK(logs.Count(NoInstanceBufferTemplate) == 1);
    // 묶음 Disabled면 아무것도 하지 않는다.
    REQUIRE(static_cast<bool>(paused->SetPaused(true)));
    CHECK(!paused->IsPaused());
    for (ParticleBuffer* buffer : held) {
        buffer->ReleaseReadRef();
    }
}

// 알림 안에서 지운 인스턴스의 SetPaused는 WrongContext다.
struct RemovedContext {
    PlumeSystemBatch* batch = nullptr;
    ErrorCode pauseError = ErrorCode::None;
};

TEST(Plume_InstancePauseAfterRemoval) {
    PlumeCompiledSystemData data;
    MakeSystem(data);
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    RemovedContext context;
    context.batch = batch.Get();
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    instance->SetCompletionHandler(
        PlumeCompletionHandler::CreateLambda([&context](PlumeSystemInstance& done, bool) noexcept {
            Need(static_cast<bool>(context.batch->RemoveInstance(&done)), "remove in handler");
            context.pauseError = done.SetPaused(true).Error();
        }));
    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    instance->Deactivate(true);
    CHECK(context.pauseError == ErrorCode::WrongContext);
    CHECK(batch->PausedCount() == 0);
}

} // namespace plume_instance_pause_tests_file
