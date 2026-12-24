#include <PlumeTestFixtures/PlumeHostTimeSupport.h>

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Math/RandomStream.h>
#include <Plume/PlumeBatchTickArgs.h>
#include <Plume/PlumeResetMode.h>
#include <Plume/PlumeSimSeeds.h>
#include <Plume/PlumeSimulationHost.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>
#include <TestSupport/Test.h>

// PU5f2 solo·전진 시험이다(Docs/Design/Plume/08-Simulation/08.20-Pu5fTimeAndDeterminism.ko.md
// 8.20.3·8.20.5절). SetSolo 옮기기(상태 다섯), solo 묶음 규칙, ManualTick·MultiTick(가짜 시각
// 원천)·AdvanceSimulation(= solo ManualTick N번 bit), 처리기 안 제거·RemoveSystem 거절을 본다.
namespace plume_solo_tests_file {

using namespace rocks;
using namespace rocks::plume_host_time_test;

constexpr int32 WarmFrames = 2;
constexpr int32 AdvanceTicks = 4;
constexpr int32 MultiTicks = 4;

struct RowValues {
    int32 tag = 0;
    int32 tick = 0;
    int32 frames = 0;
    uint32 age = 0;
};

RowValues RowOf(const PlumeSystemBatch& batch, usize row) noexcept {
    RowValues values;
    values.tag = IntAt(batch, TagInt, row);
    values.tick = IntAt(batch, TickInt, row);
    values.frames = IntAt(batch, FramesInt, row);
    values.age = FloatBitsAt(batch, AgeFloat, row);
    return values;
}

bool SameRow(const RowValues& left, const RowValues& right) noexcept {
    return left.tag == right.tag && left.tick == right.tick && left.frames == right.frames &&
           left.age == right.age;
}

PlumeBatchTickArgs SoloArgs(float deltaTime) noexcept {
    PlumeBatchTickArgs args;
    args.worldDeltaTime = deltaTime;
    args.deltaTime = deltaTime;
    return args;
}

// Running 옮기기(8.20.3절): 가운데가 아닌 첫 행 인스턴스를 옮기면 마지막 행 인스턴스가 그 행으로
// 온다. 행 값·입자는 그대로이고, 호스트 Tick은 solo를 돌리지 않으며 ManualTick이 돌린다. ReInit
// 뒤에도 solo이고 SetSolo(거짓)이 home으로 돌린다.
TEST(Plume_SoloRunningTransfer) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    HandSettings hand(data);
    PlumeSimulationHost host;
    PlumeSystemBatch* home = AddHostSystem(host, hand.settings);
    PlumeSystemInstance* first = AddSpawning(*home);
    PlumeSystemInstance* second = AddSpawning(*home);
    for (int32 frame = 0; frame < WarmFrames; ++frame) {
        REQUIRE(static_cast<bool>(host.Tick(Step)));
    }

    REQUIRE(home->Running(0) == first);
    const RowValues before = RowOf(*home, 0);
    const ParticleBuffer* particles = first->Emitter(0).Particles().CurrentData();
    const int32 count = first->Emitter(0).NumParticles();
    REQUIRE(count > 0);
    CHECK(!first->IsSolo());
    REQUIRE(static_cast<bool>(host.SetSolo(*first, true)));
    PlumeSystemBatch* solo = first->Batch();
    CHECK(first->IsSolo());
    CHECK(first->IsForcedSolo());
    CHECK(solo != home);
    CHECK(solo->IsSolo());
    CHECK(!home->IsSolo());
    CHECK(host.SystemCount() == 1);
    CHECK(home->RunningCount() == 1);
    CHECK(home->Running(0) == second);
    REQUIRE(solo->RunningCount() == 1);
    CHECK(SameRow(RowOf(*solo, 0), before));
    CHECK(first->Emitter(0).Particles().CurrentData() == particles);
    CHECK(first->Emitter(0).NumParticles() == count);
    CHECK(first->State() == PlumeSystemInstanceState::Running);

    REQUIRE(static_cast<bool>(host.Tick(Step)));
    CHECK(first->TickCount() == WarmFrames);
    CHECK(second->TickCount() == WarmFrames + 1);
    REQUIRE(static_cast<bool>(host.ManualTick(*first, Step)));
    CHECK(first->TickCount() == WarmFrames + 1);

    // solo 묶음에는 AddInstance·직접 Tick이 없다.
    CHECK(solo->AddInstance({}).Error() == ErrorCode::WrongContext);
    CHECK(solo->Tick(SoloArgs(Step)).Error() == ErrorCode::WrongContext);

    REQUIRE(static_cast<bool>(first->Activate(PlumeResetMode::ReInit)));
    CHECK(first->Batch() == solo);
    REQUIRE(static_cast<bool>(host.ManualTick(*first, Step)));
    CHECK(first->TickCount() == 1);
    REQUIRE(static_cast<bool>(host.SetSolo(*first, false)));
    CHECK(first->Batch() == home);
    CHECK(!first->IsSolo());
    CHECK(!first->IsForcedSolo());
    CHECK(home->RunningCount() == 2);
    CHECK(home->Running(1) == first);
    // 이미 그 값이면 아무것도 하지 않는다.
    REQUIRE(static_cast<bool>(host.SetSolo(*first, false)));
    CHECK(first->Batch() == home);
}

// 나머지 상태 넷(8.20.3절 옮기기 테이블): PendingSpawn·PendingSpawnPaused는 목록을, Paused는
// 일시정지 셋 행을, None은 소유만 옮긴다.
TEST(Plume_SoloOtherStates) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    HandSettings hand(data);
    PlumeSimulationHost host;
    PlumeSystemBatch* home = AddHostSystem(host, hand.settings);
    PlumeSystemInstance* pending = AddSpawning(*home);
    REQUIRE(static_cast<bool>(host.SetSolo(*pending, true)));
    CHECK(pending->State() == PlumeSystemInstanceState::PendingSpawn);
    CHECK(pending->Batch()->PendingCount() == 1);
    CHECK(home->PendingCount() == 0);

    PlumeSystemInstance* pendingPaused = AddSpawning(*home);
    REQUIRE(static_cast<bool>(pendingPaused->SetPaused(true)));
    REQUIRE(static_cast<bool>(host.SetSolo(*pendingPaused, true)));
    CHECK(pendingPaused->State() == PlumeSystemInstanceState::PendingSpawnPaused);
    REQUIRE(static_cast<bool>(pendingPaused->SetPaused(false)));
    CHECK(pendingPaused->Batch()->PendingCount() == 1);

    PlumeSystemInstance* paused = AddSpawning(*home);
    REQUIRE(static_cast<bool>(host.Tick(Step)));
    REQUIRE(static_cast<bool>(paused->SetPaused(true)));
    REQUIRE(home->PausedCount() == 1);
    const int32 pausedTag = home->PausedData().CurrentData()->Int32Component(TagInt)[0];
    REQUIRE(static_cast<bool>(host.SetSolo(*paused, true)));
    CHECK(paused->State() == PlumeSystemInstanceState::Paused);
    CHECK(home->PausedCount() == 0);
    REQUIRE(paused->Batch()->PausedCount() == 1);
    CHECK(paused->Batch()->PausedData().CurrentData()->Int32Component(TagInt)[0] == pausedTag);

    PlumeSystemInstance* finished = AddSpawning(*home);
    finished->Deactivate(true);
    CHECK(finished->State() == PlumeSystemInstanceState::None);
    REQUIRE(static_cast<bool>(host.SetSolo(*finished, true)));
    CHECK(finished->IsSolo());
    CHECK(finished->State() == PlumeSystemInstanceState::None);
    REQUIRE(static_cast<bool>(host.SetSolo(*paused, false)));
    CHECK(home->PausedCount() == 1);
}

// solo 수명(8.20.3절): solo 인스턴스를 지우면 빈 solo 묶음은 다음 최상위 호출이 거둔다.
// RemoveSystem(home)은 solo 묶음과 인스턴스도 없앤다. solo가 남은 채 호스트를 없애도 된다.
TEST(Plume_SoloLifetime) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    HandSettings hand(data);
    {
        PlumeSimulationHost host;
        PlumeSystemBatch* home = AddHostSystem(host, hand.settings);
        PlumeSystemInstance* removed = AddSpawning(*home);
        REQUIRE(static_cast<bool>(host.SetSolo(*removed, true)));
        REQUIRE(static_cast<bool>(removed->Batch()->RemoveInstance(removed)));
        REQUIRE(static_cast<bool>(host.Tick(Step)));
        PlumeSystemInstance* kept = AddSpawning(*home);
        REQUIRE(static_cast<bool>(host.SetSolo(*kept, true)));
        REQUIRE(static_cast<bool>(host.RemoveSystem(home)));
        CHECK(host.SystemCount() == 0);
        CHECK(host.RemoveSystem(home).Error() == ErrorCode::NotFound);
    }

    PlumeSimulationHost host;
    PlumeSystemBatch* home = AddHostSystem(host, hand.settings);
    PlumeSystemInstance* solo = AddSpawning(*home);
    REQUIRE(static_cast<bool>(host.SetSolo(*solo, true)));
    CHECK(host.RemoveSystem(solo->Batch()).Error() == ErrorCode::NotFound);
    REQUIRE(static_cast<bool>(host.ManualTick(*solo, Step)));
}

// ManualTick(8.20.3절): 인자 → Disabled(비solo여도 성공) → solo 차례, 고정 틱 budget 이어 받기.
TEST(Plume_SoloManualTick) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    HandSettings hand(data);
    hand.settings.fixedTick = 4.0f * Step;
    PlumeSimulationHost host;
    PlumeSystemBatch* home = AddHostSystem(host, hand.settings);
    PlumeSystemInstance* instance = AddSpawning(*home);
    CHECK(host.ManualTick(*instance, Step).Error() == ErrorCode::WrongContext);
    CHECK(host.ManualTick(*instance, -Step).Error() == ErrorCode::InvalidArgument);
    REQUIRE(static_cast<bool>(host.SetSolo(*instance, true)));
    REQUIRE(static_cast<bool>(host.ManualTick(*instance, 2.0f * Step)));
    CHECK(instance->TickCount() == 0);
    REQUIRE(static_cast<bool>(host.ManualTick(*instance, 2.0f * Step)));
    CHECK(instance->TickCount() == 1);
    CHECK(instance->Age() == 4.0f * Step);

    PlumeSystemInstance* disabled = AddSpawning(*home);
    disabled->SetRequestedExecutionState(PlumeExecutionState::Disabled);
    CHECK(disabled->ActualExecutionState() == PlumeExecutionState::Disabled);
    CHECK(static_cast<bool>(host.ManualTick(*disabled, Step)));
    auto multi = host.MultiTick(*disabled, MultiTicks, Step, 0.0f);
    REQUIRE(static_cast<bool>(multi));
    CHECK(!multi.Value());
}

// MultiTick(8.20.3절): 엔진 dt = ticks × dt, step 값(비고정이면 최대 dt clamp가 비율을 시스템 dt /
// 엔진 dt로 덮어쓴다 — UE와 같다), 값 0·음수는 거짓, 가짜 시각 원천으로 2 step 뒤 멈추면 참, 끝까지
// 돌면 거짓. 유한하지 않은 값은 InvalidArgument, solo 아님은 WrongContext.
TEST(Plume_SoloMultiTick) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    HandSettings hand(data);
    FakeClock clock;
    clock.step = 0.125;
    PlumeSimulationHostSettings hostSettings;
    hostSettings.timeSource = clock.Source();
    PlumeSimulationHost host(hostSettings);
    PlumeSystemBatch* home = AddHostSystem(host, hand.settings);
    PlumeSystemInstance* instance = AddSpawning(*home);
    CHECK(host.MultiTick(*instance, MultiTicks, Step, 0.0f).Error() == ErrorCode::WrongContext);
    REQUIRE(static_cast<bool>(host.SetSolo(*instance, true)));
    const float nanFloat = platform::BitCast<float>(QuietNaNBits);
    CHECK(host.MultiTick(*instance, MultiTicks, nanFloat, 0.0f).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(host.MultiTick(*instance, MultiTicks, Step, nanFloat).Error() ==
          ErrorCode::InvalidArgument);
    auto none = host.MultiTick(*instance, 0, Step, 0.0f);
    REQUIRE(static_cast<bool>(none));
    CHECK(!none.Value());
    auto negative = host.MultiTick(*instance, MultiTicks, -Step, 0.0f);
    REQUIRE(static_cast<bool>(negative));
    CHECK(!negative.Value());
    CHECK(instance->TickCount() == 0);

    auto full = host.MultiTick(*instance, MultiTicks, Step, 0.0f);
    REQUIRE(static_cast<bool>(full));
    CHECK(!full.Value());
    CHECK(instance->TickCount() == MultiTicks);
    const PlumeEngineFrame& frame = instance->Frame();
    CHECK(frame.systemCurrentTimeStep == MultiTicks - 1);
    CHECK(frame.systemNumTimeSteps == MultiTicks);
    CHECK(Bits(frame.systemTimeStepFraction) == Bits(Step / (MultiTicks * Step)));
    CHECK(Bits(frame.deltaTime) == Bits(Step));
    CHECK(Bits(frame.worldDeltaTime) == Bits(MultiTicks * Step));

    // 끝 시각 = 0.125 + 0.25 = 0.375: step 0 뒤 0.25, step 1 뒤 0.375 ≥ 끝 → 2 step.
    clock.now = 0.0;
    auto stopped = host.MultiTick(*instance, MultiTicks, Step, 0.25f);
    REQUIRE(static_cast<bool>(stopped));
    CHECK(stopped.Value());
    CHECK(instance->TickCount() == MultiTicks + 2);
    CHECK(instance->Frame().systemCurrentTimeStep == 1);

    // dtPerTick 0.25 > 최대 dt 0.125: step dt 0.125, 비율 0.125 / 0.5, 엔진 dt 0.5.
    const float before = instance->Age();
    auto clamped = host.MultiTick(*instance, 2, 0.25f, 0.0f);
    REQUIRE(static_cast<bool>(clamped));
    CHECK(instance->Age() == before + 0.25f);
    CHECK(Bits(instance->Frame().deltaTime) == Bits(0.125f));
    CHECK(Bits(instance->Frame().worldDeltaTime) == Bits(0.5f));
    CHECK(Bits(instance->Frame().systemTimeStepFraction) == Bits(0.25f));
}

// 최대 dt를 끄면 MultiTick 비율은 (i + 1) / ticks 그대로다(8.20.1절).
TEST(Plume_SoloMultiTickWithoutClamp) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    HandSettings hand(data);
    PlumeSimulationHostSettings hostSettings;
    hostSettings.limitDeltaTime = false;
    PlumeSimulationHost host(hostSettings);
    PlumeSystemInstance* instance = AddSpawning(*AddHostSystem(host, hand.settings));
    REQUIRE(static_cast<bool>(host.SetSolo(*instance, true)));
    auto ran = host.MultiTick(*instance, MultiTicks, 0.25f, 0.0f);
    REQUIRE(static_cast<bool>(ran));
    CHECK(!ran.Value());
    CHECK(instance->Age() == MultiTicks * 0.25f);
    CHECK(Bits(instance->Frame().systemTimeStepFraction) == Bits(1.0f));
    CHECK(Bits(instance->Frame().deltaTime) == Bits(0.25f));
}

// 꺼진 묶음(8.20.3절): 꺼진 home 인스턴스는 solo로 옮길 수 없고(WrongContext), solo에서 꺼진
// home으로 돌아오면 Disabled가 된다(묶음 Disable이 인스턴스에 하는 일).
TEST(Plume_SoloDisabledHome) {
    PlumeCompiledSystemData data;
    HandOptions options = HostOptions();
    options.updateFault = ScriptFault::DropRows; // 시스템 갱신 실행이 실패해 묶음이 꺼진다
    MakeSystem(data, options);
    HandSettings hand(data);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeSimulationHost host;
    PlumeSystemBatch* home = AddHostSystem(host, hand.settings);
    PlumeSystemInstance* away = AddSpawning(*home);
    REQUIRE(static_cast<bool>(host.SetSolo(*away, true)));
    PlumeSystemInstance* stayed = AddSpawning(*home);
    REQUIRE(static_cast<bool>(host.Tick(Step)));
    REQUIRE(home->IsDisabled());
    CHECK(stayed->ActualExecutionState() == PlumeExecutionState::Disabled);
    CHECK(host.SetSolo(*stayed, true).Error() == ErrorCode::WrongContext);
    CHECK(away->State() == PlumeSystemInstanceState::PendingSpawn);
    REQUIRE(static_cast<bool>(host.SetSolo(*away, false)));
    CHECK(away->Batch() == home);
    CHECK(away->ActualExecutionState() == PlumeExecutionState::Disabled);
    CHECK(away->State() == PlumeSystemInstanceState::None);
    CHECK(logs.Count(DisabledTemplate) == 1);
}

// AdvanceSimulation(8.20.3절): N tick = 새 solo에서 ManualTick N번 결과(bit), 원래 묶음으로
// 돌아온다. 일시정지·ticks 0이면 아무것도 하지 않는다. ByTime은 floor(time / dt)번이고 dt ≤
// 1e-8이면 무시한다.
TEST(Plume_AdvanceSimulationMatchesManualTicks) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    HandSettings hand(data);
    PlumeSimulationHost advancedHost;
    PlumeSystemBatch* advancedHome = AddHostSystem(advancedHost, hand.settings);
    PlumeSystemInstance* advanced = AddSpawning(*advancedHome);
    PlumeSimulationHost manualHost;
    PlumeSystemBatch* manualHome = AddHostSystem(manualHost, hand.settings);
    PlumeSystemInstance* manual = AddSpawning(*manualHome);
    REQUIRE(static_cast<bool>(advancedHost.AdvanceSimulation(*advanced, AdvanceTicks, Step)));
    CHECK(advanced->Batch() == advancedHome);
    CHECK(!advanced->IsSolo());
    CHECK(advanced->State() == PlumeSystemInstanceState::Running);
    REQUIRE(static_cast<bool>(manualHost.SetSolo(*manual, true)));
    for (int32 tick = 0; tick < AdvanceTicks; ++tick) {
        REQUIRE(static_cast<bool>(manualHost.ManualTick(*manual, Step)));
    }

    REQUIRE(static_cast<bool>(manualHost.SetSolo(*manual, false)));
    CHECK(advanced->TickCount() == AdvanceTicks);
    CHECK(advanced->Emitter(0).NumParticles() > 0);
    CHECK(SameInstance(*advanced, *manual));

    REQUIRE(static_cast<bool>(advancedHost.AdvanceSimulation(*advanced, 0, Step)));
    CHECK(advanced->TickCount() == AdvanceTicks);
    REQUIRE(static_cast<bool>(advanced->SetPaused(true)));
    REQUIRE(static_cast<bool>(advancedHost.AdvanceSimulation(*advanced, AdvanceTicks, Step)));
    CHECK(advanced->TickCount() == AdvanceTicks);
    REQUIRE(static_cast<bool>(advanced->SetPaused(false)));
    REQUIRE(static_cast<bool>(advancedHost.AdvanceSimulationByTime(*advanced, 0.25f, 0.0625f)));
    CHECK(advanced->TickCount() == AdvanceTicks + 4);
    REQUIRE(static_cast<bool>(advancedHost.AdvanceSimulationByTime(*advanced, 0.25f, 0.0f)));
    CHECK(advanced->TickCount() == AdvanceTicks + 4);
    const float nanFloat = platform::BitCast<float>(QuietNaNBits);
    CHECK(advancedHost.AdvanceSimulationByTime(*advanced, nanFloat, Step).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(advancedHost.AdvanceSimulation(*advanced, 1, -Step).Error() ==
          ErrorCode::InvalidArgument);

    // 완료 인스턴스는 아무것도 하지 않는다(solo로 옮기지도 않는다).
    advanced->Deactivate(true);
    const int32 finishedTicks = advanced->TickCount();
    REQUIRE(static_cast<bool>(advancedHost.AdvanceSimulation(*advanced, AdvanceTicks, Step)));
    CHECK(advanced->TickCount() == finishedTicks);
    CHECK(advanced->Batch() == advancedHome);
}

// 전진 중 처리기(8.20.3절): 처리기의 RemoveSystem(home)은 WrongContext, 처리기가 인스턴스를 지우면
// 남은 step을 건너뛰고 인스턴스를 없앤다(그 뒤 home에도 solo에도 없다).
TEST(Plume_AdvanceSimulationHandlerRemoves) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    HandSettings hand(data);
    PlumeSimulationHost host;
    PlumeSystemBatch* home = AddHostSystem(host, hand.settings);
    PlumeSystemInstance* instance = AddSpawning(*home);
    int32 calls = 0;
    ErrorCode removeSystem = ErrorCode::None;
    bool removed = false;
    instance->SetCompletionHandler(
        PlumeCompletionHandler::CreateLambda([&](PlumeSystemInstance& done, bool) noexcept {
            ++calls;
            removeSystem = host.RemoveSystem(home).Error();
            removed = static_cast<bool>(done.Batch()->RemoveInstance(&done));
        }));
    SetUserState(*instance, PlumeExecutionState::Complete);
    REQUIRE(static_cast<bool>(host.AdvanceSimulation(*instance, AdvanceTicks, Step)));
    CHECK(calls == 1);
    CHECK(removeSystem == ErrorCode::WrongContext);
    CHECK(removed);
    CHECK(home->RunningCount() == 0);
    CHECK(home->PendingCount() == 0);
    CHECK(host.SystemCount() == 1);
    REQUIRE(static_cast<bool>(host.Tick(Step)));
    REQUIRE(static_cast<bool>(host.RemoveSystem(home)));
}

// 처리기 안 solo API는 WrongContext다(호스트 Tick 중·알림 중).
TEST(Plume_SoloApiInsideHandler) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    HandSettings hand(data);
    PlumeSimulationHost host;
    PlumeSystemBatch* home = AddHostSystem(host, hand.settings);
    PlumeSystemInstance* instance = AddSpawning(*home);
    ErrorCode results[4] = {ErrorCode::None, ErrorCode::None, ErrorCode::None, ErrorCode::None};
    instance->SetCompletionHandler(
        PlumeCompletionHandler::CreateLambda([&](PlumeSystemInstance& done, bool) noexcept {
            results[0] = host.SetSolo(done, true).Error();
            results[1] = host.ManualTick(done, Step).Error();
            results[2] = host.MultiTick(done, 1, Step, 0.0f).Error();
            results[3] = host.AdvanceSimulation(done, 1, Step).Error();
        }));
    SetUserState(*instance, PlumeExecutionState::Complete);
    REQUIRE(static_cast<bool>(host.Tick(Step)));
    for (const ErrorCode result : results) {
        CHECK(result == ErrorCode::WrongContext);
    }

    CHECK(!instance->IsSolo());
}

} // namespace plume_solo_tests_file
