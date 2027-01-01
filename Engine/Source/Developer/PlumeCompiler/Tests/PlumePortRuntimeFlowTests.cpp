#include "PlumePortRuntimeRig.h"

#include <Core/Math/RandomStream.h>
#include <Core/Math/Transform.h>
#include <Plume/PlumeInstanceSimSettings.h>
#include <Plume/PlumeLimits.h>
#include <Plume/PlumeSimSeeds.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// PU8d2b 포트 실행 시뮬레이션 보강
// 시험이다(Docs/Design/Plume/09-DataPorts/09.10-Pu8dPortRuntime.ko.md 9.10.9절 PU8d2b): PU8d1
// 틀(PlumePortRuntimeRig.h)로 이벤트 처리기 스크립트의 포트 호출, 보간 생성의 같은 data, 고정 tick
// 걸음, tile 재설정 프레임, 결합 재설정의 해제 차례, 뒤 tick 재초기화 실패, solo 공유 결합 실패,
// 호스트 없는 warmup ReInit, 행 병렬 실행을 본다.
namespace rocks::plume_compiler_test::port_runtime_flow_test {

using namespace port_runtime_test;

namespace {

// 고정 tick 걸음 수와 걸음 dt다(프레임마다 두 걸음).
constexpr uint32 FlowStepsPerFrame = 2;
constexpr float FlowFixedStep = RuntimeDelta / static_cast<float>(FlowStepsPerFrame);
// 결합 장면(BindingScene)의 입자 Tick 근원 수다(생성 PTick·갱신 UTick).
constexpr uint32 FlowParticleTickSources = 2;
// 처리기 시험: A 입자 갱신이 처음 이벤트를 쓰는 프레임이다(첫 프레임 생성 입자는 그 프레임 갱신을
// 돌지 않는다). A는 프레임마다 RuntimeSpawnCount개를 만들고 죽지 않는다.
constexpr int32 FlowFirstEventFrame = 2;
// tile 재설정 시험: 소유자가 건너가는 tile 수(호스트 문턱 PlumeDefaultLwcTileRecache와 같다)와 그
// 전 프레임 수다.
constexpr double FlowTileJump = 2.0;
constexpr int32 FlowFramesBeforeJump = 2;
constexpr StringView FlowTileResetTemplate =
    "System {Name} instance required LWC tile recache and was reset";
// 병렬 시험: worker 수, 인스턴스 수, 프레임 수(입자 갱신 행이 병렬 문턱 RuntimeSmallChunk에
// 닿도록).
constexpr uint32 FlowWorkers = 4;
constexpr usize FlowParallelInstances = 20;
constexpr int32 FlowParallelFrames = 6;
// 뒤 tick 재초기화 시험: 이 프레임의 뒤 tick이 재초기화를 요청한다.
constexpr uint32 FlowPostReinitFrame = 2;

// 소유자를 position에 둔 변환이다.
Transform FlowTransform(const Vec3d& position) noexcept {
    Transform transform;
    transform.translation = position;
    return transform;
}

// 병렬 시험 한 번의 결과다: 모든 인스턴스 값이 기대와 같은가와 결합·초기화 수.
struct FlowParallelOutcome {
    bool valuesMatch = false;
    uint32 systemBinds = 0;
    uint32 particleBinds = 0;
    uint32 scaleBinds = 0;
    uint32 systemInits = 0;
    uint32 particleInits = 0;
    bool paired = false;
};

// 결합 장면 인스턴스 FlowParallelInstances개를 chunk 8·병렬 문턱 8로 돌린다(scheduler가 null이면
// 직렬). 인스턴스 k의 System.F0 = k + 1(인스턴스별 InitCount), F1 = 입력 × 배율, 입자 X0 = 프레임
// 수, X1 = 입력 × 배율이어야 한다.
FlowParallelOutcome FlowRunParallel(PortScriptEnv& env, WorkerScheduler* scheduler) noexcept {
    FlowParallelOutcome outcome;
    RuntimeLog systemLog;
    RuntimeLog particleLog;
    RuntimeLog scaleLog;
    const LogRuntime system(systemLog, LogSettings());
    const LogRuntime particle(particleLog, LogSettings());
    const ScaleRuntime scale(scaleLog, false);
    {
        RuntimeScene scene(env);
        BindingScene(scene);
        const RuntimeHostOptions options{.chunkRows = RuntimeSmallChunk,
                                         .parallelThreshold = RuntimeSmallChunk,
                                         .scheduler = scheduler};
        RuntimeRun run(env, scene, Span<const PlumeUserParameterDecl>(), options);
        auto batch = run.Add(run.Pick(&system, &particle, &scale));
        Need(static_cast<bool>(batch), "parallel port batch was not made");
        PlumeSystemInstance* instances[FlowParallelInstances] = {};
        for (PlumeSystemInstance*& instance : instances) {
            instance = RuntimeRun::Instance(*batch.Value());
        }

        for (int32 frame = 1; frame <= FlowParallelFrames; ++frame) {
            run.Tick();
        }

        bool match = true;
        const float scaled = RuntimeScaleInput * RuntimeScale;
        for (usize index = 0; index < FlowParallelInstances; ++index) {
            const PlumeSystemInstance& instance = *instances[index];
            match =
                match && run.SystemFloat(instance, "System.F0") == static_cast<float>(index + 1);
            match = match && run.SystemFloat(instance, "System.F1") == scaled;
            match = match && run.AllParticles(instance, "Particles.X0",
                                              static_cast<float>(FlowParallelFrames));
            match = match && run.AllParticles(instance, "Particles.X1", scaled);
        }

        outcome.valuesMatch = match;
    }

    outcome.systemBinds = systemLog.binds;
    outcome.particleBinds = particleLog.binds;
    outcome.scaleBinds = scaleLog.binds;
    outcome.systemInits = systemLog.inits;
    outcome.particleInits = particleLog.inits;
    outcome.paired = Paired(systemLog) && Paired(particleLog);
    return outcome;
}

} // namespace

TEST(PlumePortRuntime_EventHandler) {
    // A 입자 갱신이 Hit를 쓰고 B 처리기(A의 Hit, SpawnedParticles 1)가 Tick PreTicks → X0다. 처리기
    // 근원은 인스턴스마다 초기화·결합 한 번이고, B 입자 값은 그 입자가 생긴 프레임의 앞 tick 수다
    // (A → B 차례라 그 프레임 이벤트를 받는다 — 프레임 f에 A 입자 2(f − 1)개가 이벤트를 쓴다).
    PortScriptEnv env;
    RuntimeLog systemLog;
    RuntimeLog particleLog;
    RuntimeLog scaleLog;
    const LogRuntime system(systemLog, LogSettings());
    const LogRuntime particle(particleLog, LogSettings());
    const ScaleRuntime scale(scaleLog, false);
    {
        RuntimeScene scene(env);
        scene.WriteHit();
        scene.ReceiverTick("HTick", "Particles.X0");
        RuntimeRun run(env, scene);
        REQUIRE(run.data.emitters.Size() == RuntimeMaxEmitters);
        REQUIRE(run.data.portSources.Size() == 1);
        CHECK(run.data.portSources[0].kind == PlumePortSourceKind::Object);
        auto batch = run.Add(run.Pick(&system, &particle, &scale));
        REQUIRE(static_cast<bool>(batch));
        PlumeSystemInstance* instance = RuntimeRun::Instance(*batch.Value());
        CHECK(particleLog.inits == 1);
        CHECK(particleLog.binds == 1);
        run.Tick();
        CHECK(instance->Emitter(1).NumParticles() == 0);
        for (int32 frame = FlowFirstEventFrame; frame <= RuntimeFrames; ++frame) {
            run.Tick();
            const auto last = static_cast<float>(frame);
            float top = 0.0f;
            CHECK(run.ParticlesWithin(*instance, 1, "Particles.X0",
                                      static_cast<float>(FlowFirstEventFrame), last, top));
            CHECK(top == last);
            // 받은 이벤트 합: Σ_{k=2..f} RuntimeSpawnCount × (k − 1) = f(f − 1).
            CHECK(instance->Emitter(1).NumParticles() == frame * (frame - 1));
        }

        CHECK(particleLog.preTicks == static_cast<uint32>(RuntimeFrames));
        CHECK(particleLog.binds == 1);
    }

    CHECK(Paired(particleLog));
    CHECK(particleLog.destroys == 1);
}

TEST(PlumePortRuntime_CollectionSourceUnsupported) {
    // 컬렉션 포트 근원은 값 채우기(PU11a2) 전이라 묶음 만들기가 Unsupported로 실패한다(빈 객체로
    // 도는 조용한 대체가 아니다 — Docs/Design/Plume/12-GameplayIntegration/
    // 12.11-Pu11a1CollectionCompile.ko.md 12.11.10절 PUD530).
    PortScriptEnv env;
    RuntimeLog systemLog;
    RuntimeLog particleLog;
    RuntimeLog scaleLog;
    const LogRuntime system(systemLog, LogSettings());
    const LogRuntime particle(particleLog, LogSettings());
    const ScaleRuntime scale(scaleLog, false);
    RuntimeScene scene(env);
    scene.WriteHit();
    scene.ReceiverTick("HTick", "Particles.X0");
    RuntimeRun run(env, scene);
    REQUIRE(run.data.portSources.Size() == 1);
    const RuntimeTable table = run.Pick(&system, &particle, &scale);
    run.data.portSources[0].kind = PlumePortSourceKind::Collection;
    auto batch = run.Add(table);
    REQUIRE(!batch);
    CHECK(batch.Error() == ErrorCode::Unsupported);
    CHECK(particleLog.inits == 0);
}

TEST(PlumePortRuntime_Interpolated) {
    // 한 Tick Input 노드가 입자 생성(InitCount → X0)·갱신(InitCount → X1) 둘에 이어진다. 보간
    // 생성이면 갱신 원소가 생성 원소의 근원을 쓴다(근원 하나·초기화 한 번·두 값 1 — PUD263). 보간이
    // 없으면 근원 둘·초기화 둘(생성 1, 갱신 2)이다. 보간 없는 이미터의 이번 프레임 생성 입자는
    // 갱신을 돌지 않아 X1이 0으로 남는다.
    PortScriptEnv env;
    RuntimeLog interpolatedLog;
    RuntimeLog plainLog;
    RuntimeLog systemLog;
    RuntimeLog scaleLog;
    const LogRuntime system(systemLog, LogSettings());
    const LogRuntime interpolatedParticle(interpolatedLog, LogSettings());
    const LogRuntime plainParticle(plainLog, LogSettings());
    const ScaleRuntime scale(scaleLog, false);
    {
        RuntimeScene scene(env);
        const Guid port = scene.ParticleTickInput("PTick");
        scene.ParticleTickFrom(true, port, "InitCount", "Particles.X0");
        scene.ParticleTickFrom(false, port, "InitCount", "Particles.X1");
        scene.interpolation = PlumeInterpolatedSpawnMode::Interpolation;
        RuntimeRun run(env, scene);
        CHECK(run.data.portSources.Size() == 1);
        auto batch = run.Add(run.Pick(&system, &interpolatedParticle, &scale));
        REQUIRE(static_cast<bool>(batch));
        PlumeSystemInstance* instance = RuntimeRun::Instance(*batch.Value());
        CHECK(interpolatedLog.inits == 1);
        run.Tick();
        run.Tick();
        CHECK(run.AllParticles(*instance, "Particles.X0", 1.0f));
        CHECK(run.AllParticles(*instance, "Particles.X1", 1.0f));
    }

    {
        RuntimeScene scene(env);
        const Guid port = scene.ParticleTickInput("PTick");
        scene.ParticleTickFrom(true, port, "InitCount", "Particles.X0");
        scene.ParticleTickFrom(false, port, "InitCount", "Particles.X1");
        RuntimeRun run(env, scene);
        CHECK(run.data.portSources.Size() == 2);
        auto batch = run.Add(run.Pick(&system, &plainParticle, &scale));
        REQUIRE(static_cast<bool>(batch));
        PlumeSystemInstance* instance = RuntimeRun::Instance(*batch.Value());
        CHECK(plainLog.inits == 2);
        run.Tick();
        run.Tick();
        CHECK(run.AllParticles(*instance, "Particles.X0", 1.0f));
        float top = 0.0f;
        CHECK(run.ParticlesWithin(*instance, 0, "Particles.X1", 0.0f, 2.0f, top));
        CHECK(top == 2.0f);
    }

    CHECK(Paired(interpolatedLog));
    CHECK(Paired(plainLog));
}

TEST(PlumePortRuntime_FixedTick) {
    // 고정 tick이 프레임 dt의 절반이면 프레임마다 두 걸음이고 앞·뒤 tick도 걸음마다 한 번(받는 dt는
    // 걸음 dt)이다. 입자 X0(생성·갱신 PreTicks)는 지금까지 걸음 수이고 결합은 다시 하지 않는다.
    PortScriptEnv env;
    RuntimeLog systemLog;
    RuntimeLog particleLog;
    RuntimeLog scaleLog;
    LogSettings stepped;
    stepped.tickDelta = FlowFixedStep;
    const LogRuntime system(systemLog, stepped);
    const LogRuntime particle(particleLog, stepped);
    const ScaleRuntime scale(scaleLog, false);
    {
        RuntimeScene scene(env);
        BindingScene(scene);
        RuntimeRun run(env, scene);
        RuntimeBatchOptions options;
        options.fixedTick = FlowFixedStep;
        auto batch = run.Add(run.Pick(&system, &particle, &scale), options);
        REQUIRE(static_cast<bool>(batch));
        PlumeSystemInstance* instance = RuntimeRun::Instance(*batch.Value());
        for (int32 frame = 1; frame <= RuntimeFrames; ++frame) {
            run.Tick();
            const uint32 steps = FlowStepsPerFrame * static_cast<uint32>(frame);
            CHECK(run.AllParticles(*instance, "Particles.X0", static_cast<float>(steps)));
            CHECK(systemLog.preTicks == steps);
            CHECK(systemLog.postTicks == steps);
            CHECK(particleLog.preTicks == FlowParticleTickSources * steps);
        }

        CHECK(systemLog.binds == 1);
        CHECK(particleLog.binds == 2);
        CHECK(systemLog.badData == 0);
        CHECK(particleLog.badData == 0);
    }

    CHECK(Paired(systemLog));
    CHECK(Paired(particleLog));
}

TEST(PlumePortRuntime_TileReset) {
    // 소유자가 2 tile 건너가면(모드 ResetSimulation) tile 다시 정하기가 ResetAll 결합 재설정을
    // 한다: 그 프레임에 근원마다 해제·초기화 한 번(새 번호), 앞 tick 한 번(PreTicks 1), Warning 한
    // 번. 그 재초기화가 실패하면 Error 로그 하나·바깥 완료 알림 한 번·그 프레임 앞 tick 없음이고
    // 묶음은 꺼지지 않는다.
    PortScriptEnv env;
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    const Vec3d jumped(FlowTileJump * static_cast<double>(PlumeLwcTileSize), 0.0, 0.0);
    RuntimeBatchOptions options;
    options.tileMode = PlumeLwcTileUpdateMode::ResetSimulation;
    {
        RuntimeLog systemLog;
        RuntimeLog particleLog;
        RuntimeLog scaleLog;
        const LogRuntime system(systemLog, LogSettings());
        const LogRuntime particle(particleLog, LogSettings());
        const ScaleRuntime scale(scaleLog, false);
        {
            RuntimeScene scene(env);
            BindingScene(scene);
            RuntimeRun run(env, scene);
            auto batch = run.Add(run.Pick(&system, &particle, &scale), options);
            REQUIRE(static_cast<bool>(batch));
            PlumeSystemInstance* instance = RuntimeRun::Instance(*batch.Value());
            for (int32 frame = 1; frame <= FlowFramesBeforeJump; ++frame) {
                run.Tick();
            }

            REQUIRE(systemLog.preTicks == static_cast<uint32>(FlowFramesBeforeJump));
            const uint32 warnings = logs.Count(LogLevel::Warning, FlowTileResetTemplate);
            REQUIRE(instance->SetTransform(FlowTransform(jumped)).IsOk());
            run.Tick();
            CHECK(logs.Count(LogLevel::Warning, FlowTileResetTemplate) == warnings + 1);
            CHECK(systemLog.inits == 2);
            CHECK(systemLog.destroys == 1);
            CHECK(particleLog.inits == 4);
            CHECK(particleLog.destroys == 2);
            // 앞 tick은 그 프레임에 한 번이다.
            CHECK(systemLog.preTicks == static_cast<uint32>(FlowFramesBeforeJump + 1));
            CHECK(particleLog.preTicks ==
                  FlowParticleTickSources * static_cast<uint32>(FlowFramesBeforeJump + 1));
            CHECK(run.SystemFloat(*instance, "System.F0") == 2.0f);
            CHECK(run.AllParticles(*instance, "Particles.X0", 1.0f));
        }

        CHECK(Paired(systemLog));
        CHECK(Paired(particleLog));
    }

    {
        RuntimeLog systemLog;
        RuntimeLog particleLog;
        RuntimeLog scaleLog;
        LogSettings failing;
        // 입자 근원 둘의 처음 초기화만 성공한다.
        failing.failInitAfter = 2;
        const LogRuntime system(systemLog, LogSettings());
        const LogRuntime particle(particleLog, failing);
        const ScaleRuntime scale(scaleLog, false);
        {
            RuntimeScene scene(env);
            BindingScene(scene);
            RuntimeRun run(env, scene);
            auto batch = run.Add(run.Pick(&system, &particle, &scale), options);
            REQUIRE(static_cast<bool>(batch));
            PlumeSystemInstance* instance = RuntimeRun::Instance(*batch.Value());
            int32 completions = 0;
            bool external = false;
            instance->SetCompletionHandler(PlumeCompletionHandler::CreateLambda(
                [&](PlumeSystemInstance&, bool completedExternally) noexcept {
                    ++completions;
                    external = completedExternally;
                }));

            for (int32 frame = 1; frame <= FlowFramesBeforeJump; ++frame) {
                run.Tick();
            }

            const uint32 before = logs.Count(LogLevel::Error, InitTemplate);
            REQUIRE(instance->SetTransform(FlowTransform(jumped)).IsOk());
            run.Tick();
            CHECK(instance->IsComplete());
            CHECK(completions == 1);
            CHECK(external);
            CHECK(logs.Count(LogLevel::Error, InitTemplate) == before + 1);
            CHECK(particleLog.initFailures == 1);
            CHECK(systemLog.preTicks == static_cast<uint32>(FlowFramesBeforeJump));
            CHECK(!batch.Value()->IsDisabled());
            CHECK(Paired(systemLog));
            CHECK(Paired(particleLog));
        }

        CHECK(Paired(systemLog));
        CHECK(Paired(particleLog));
    }
}

TEST(PlumePortRuntime_BindResetOrder) {
    // ReInit 결합 재설정은 BuildEmitters가 옛 이미터를 지우기 전에 포트 데이터를 해제한다(해제 때
    // 이미터 하나·입자 있음, 재설정 뒤 새 이미터는 입자 0 — 9.10.4절 "해제가 먼저"). BuildEmitters
    // 실패는 할당 실패뿐이라 직접 만들지 못하고 이 차례 확인이 "실패 뒤 블록 없음"을 대신한다.
    PortScriptEnv env;
    RuntimeLog systemLog;
    RuntimeLog particleLog;
    RuntimeLog scaleLog;
    const LogRuntime system(systemLog, LogSettings());
    const LogRuntime particle(particleLog, LogSettings());
    const ScaleRuntime scale(scaleLog, false);
    {
        RuntimeScene scene(env);
        BindingScene(scene);
        RuntimeRun run(env, scene);
        auto batch = run.Add(run.Pick(&system, &particle, &scale));
        REQUIRE(static_cast<bool>(batch));
        PlumeSystemInstance* instance = RuntimeRun::Instance(*batch.Value());
        run.Tick();
        run.Tick();
        const int32 alive = instance->Emitter(0).NumParticles();
        REQUIRE(alive > 0);
        REQUIRE(instance->Activate(PlumeResetMode::ReInit).IsOk());
        CHECK(particleLog.destroys == 2);
        CHECK(particleLog.destroyEmitters == 1);
        CHECK(particleLog.destroyParticles == alive);
        CHECK(systemLog.destroyParticles == alive);
        CHECK(instance->Emitter(0).NumParticles() == 0);
        CHECK(particleLog.inits == 4);
        CHECK(systemLog.inits == 2);
        run.Tick();
        CHECK(run.AllParticles(*instance, "Particles.X0", 1.0f));
    }

    CHECK(Paired(systemLog));
    CHECK(Paired(particleLog));
}

TEST(PlumePortRuntime_PostTickReinitFailure) {
    // 뒤 tick 재초기화 요청(둘째 프레임)이 실패하면 그 프레임 시뮬레이션은 끝난 뒤(tick 수 + 1)
    // 인스턴스가 완료된다(Error 로그 하나·알림 한 번, external 참). 다음 프레임에는 앞 tick이 없다.
    PortScriptEnv env;
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    RuntimeLog systemLog;
    RuntimeLog particleLog;
    RuntimeLog scaleLog;
    LogSettings failing;
    failing.postReinitEvery = FlowPostReinitFrame;
    // 입자 근원 둘의 처음 초기화만 성공한다.
    failing.failInitAfter = 2;
    const LogRuntime system(systemLog, LogSettings());
    const LogRuntime particle(particleLog, failing);
    const ScaleRuntime scale(scaleLog, false);
    {
        RuntimeScene scene(env);
        BindingScene(scene);
        RuntimeRun run(env, scene);
        auto batch = run.Add(run.Pick(&system, &particle, &scale));
        REQUIRE(static_cast<bool>(batch));
        PlumeSystemInstance* instance = RuntimeRun::Instance(*batch.Value());
        int32 completions = 0;
        bool external = false;
        instance->SetCompletionHandler(PlumeCompletionHandler::CreateLambda(
            [&](PlumeSystemInstance&, bool completedExternally) noexcept {
                ++completions;
                external = completedExternally;
            }));

        run.Tick();
        REQUIRE(!instance->IsComplete());
        const uint32 ticked = batch.Value()->TickCount();
        const uint32 before = logs.Count(LogLevel::Error, InitTemplate);
        run.Tick();
        CHECK(instance->IsComplete());
        CHECK(completions == 1);
        CHECK(external);
        CHECK(batch.Value()->TickCount() == ticked + 1);
        CHECK(logs.Count(LogLevel::Error, InitTemplate) == before + 1);
        CHECK(particleLog.initFailures == 1);
        const uint32 preTicks = systemLog.preTicks;
        run.Tick();
        CHECK(systemLog.preTicks == preTicks);
        CHECK(!batch.Value()->IsDisabled());
    }

    CHECK(Paired(systemLog));
    CHECK(Paired(particleLog));
}

TEST(PlumePortRuntime_SoloSharedBindFailure) {
    // solo 묶음은 home의 포트 테이블로 시스템 스크립트 공유 결합을 다시 만든다. 그 결합이 실패하면
    // SetSolo(true)가 그 오류(NotFound)·Error 로그 하나이고 인스턴스는 home에 남아 계속 돈다(해제·
    // 다시 초기화 없음). 스위치를 끄면 SetSolo가 성공하고 인스턴스 포트는 다시 결합하지 않는다.
    PortScriptEnv env;
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    RuntimeLog systemLog;
    RuntimeLog particleLog;
    RuntimeLog scaleLog;
    bool failShared = false;
    const LogRuntime system(systemLog, LogSettings());
    const LogRuntime particle(particleLog, LogSettings());
    const ScaleRuntime scale(scaleLog, &failShared);
    {
        RuntimeScene scene(env);
        BindingScene(scene);
        RuntimeRun run(env, scene);
        auto batch = run.Add(run.Pick(&system, &particle, &scale));
        REQUIRE(static_cast<bool>(batch));
        PlumeSystemInstance* instance = RuntimeRun::Instance(*batch.Value());
        run.Tick();
        failShared = true;
        const uint32 before = logs.Count(LogLevel::Error, SharedBindTemplate);
        auto solo = run.host.SetSolo(*instance, true);
        CHECK((!solo && solo.Error() == ErrorCode::NotFound));
        CHECK(!instance->IsSolo());
        CHECK(instance->Batch() == batch.Value());
        CHECK(logs.Count(LogLevel::Error, SharedBindTemplate) == before + 1);
        CHECK(systemLog.destroys == 0);
        CHECK(particleLog.destroys == 0);
        CHECK(systemLog.inits == 1);
        CHECK(particleLog.inits == 2);
        // home 묶음에서 계속 돈다(앞 tick 한 번 더).
        const uint32 homeTicks = systemLog.preTicks;
        run.Tick();
        CHECK(!instance->IsComplete());
        CHECK(systemLog.preTicks == homeTicks + 1);
        CHECK(run.SystemFloat(*instance, "System.F0") == 1.0f);

        failShared = false;
        const uint32 systemBinds = systemLog.binds;
        const uint32 particleBinds = particleLog.binds;
        REQUIRE(run.host.SetSolo(*instance, true).IsOk());
        CHECK(instance->IsSolo());
        CHECK(systemLog.binds == systemBinds);
        CHECK(particleLog.binds == particleBinds);
        // 호스트 Tick은 solo 묶음을 돌리지 않는다(ManualTick이 돈다). solo가 다시 만든 공유
        // 결합으로 System.F1을 계산한다.
        const uint32 soloTicks = systemLog.preTicks;
        REQUIRE(run.host.ManualTick(*instance, RuntimeDelta).IsOk());
        CHECK(systemLog.preTicks == soloTicks + 1);
        CHECK(run.SystemFloat(*instance, "System.F0") == 1.0f);
        CHECK(run.SystemFloat(*instance, "System.F1") == RuntimeScaleInput * RuntimeScale);
        CHECK(run.AllParticles(*instance, "Particles.X1", RuntimeScaleInput * RuntimeScale));
    }

    CHECK(Paired(systemLog));
    CHECK(Paired(particleLog));
}

TEST(PlumePortRuntime_WarmupWithoutHost) {
    // 호스트 없는 묶음은 solo 묶음을 만들 수 없어 warmup 재설정을 무엇이든 바꾸기 전에 거절한다
    // (WrongContext): warmup override 뒤 ReInit은 포트 데이터를 그대로 두고(해제·초기화 없음,
    // 인스턴스는 계속 실행), warmup 설정 AddInstance는 초기화하지 않는다.
    PortScriptEnv env;
    RuntimeLog systemLog;
    RuntimeLog particleLog;
    RuntimeLog scaleLog;
    const LogRuntime system(systemLog, LogSettings());
    const LogRuntime particle(particleLog, LogSettings());
    const ScaleRuntime scale(scaleLog, false);
    {
        RuntimeScene scene(env);
        BindingScene(scene);
        RuntimeRun run(env, scene);
        const RuntimeTable table = run.Pick(&system, &particle, &scale);
        // 인스턴스가 stream을 가리키므로 묶음보다 먼저 만든다.
        RandomStream stream(RuntimeHostSeed, PlumeHostRandomStream);
        auto batch = PlumeSystemBatch::Create(run.Settings(table));
        REQUIRE(static_cast<bool>(batch));
        auto added = batch.Value()->AddInstance(PlumeInstanceSimSettings{}, stream);
        REQUIRE(static_cast<bool>(added));
        PlumeSystemInstance* instance = added.Value();
        CHECK(systemLog.inits == 1);
        CHECK(particleLog.inits == 2);
        REQUIRE(instance->SetWarmupOverride(RuntimeWarmupTicks, RuntimeDelta).IsOk());
        auto reinit = instance->Activate(PlumeResetMode::ReInit);
        CHECK((!reinit && reinit.Error() == ErrorCode::WrongContext));
        CHECK(systemLog.destroys == 0);
        CHECK(particleLog.destroys == 0);
        CHECK(systemLog.inits == 1);
        CHECK(particleLog.inits == 2);
        CHECK(!instance->IsComplete());
        CHECK(instance->RequestedExecutionState() == PlumeExecutionState::Active);

        PlumeInstanceSimSettings warmed;
        warmed.warmupTickCount = RuntimeWarmupTicks;
        warmed.warmupTickDelta = RuntimeDelta;
        auto rejected = batch.Value()->AddInstance(warmed, stream);
        CHECK((!rejected && rejected.Error() == ErrorCode::WrongContext));
        CHECK(systemLog.inits == 1);
        CHECK(particleLog.inits == 2);
    }

    CHECK(Paired(systemLog));
    CHECK(Paired(particleLog));
}

TEST(PlumePortRuntime_Parallel) {
    // worker 넷·chunk 8·병렬 문턱 8로 인스턴스 스물을 돌린 값(시스템 인스턴스별 InitCount·Fixture
    // Scale·입자 PreTicks)과 결합·초기화 수가 scheduler 없는 실행과 같다.
    PortScriptEnv env;
    WorkerScheduler workers(env.allocator);
    WorkerSchedulerConfig config;
    config.workerCount = FlowWorkers;
    REQUIRE(static_cast<bool>(workers.Start(config)));
    const FlowParallelOutcome serial = FlowRunParallel(env, nullptr);
    const FlowParallelOutcome parallel = FlowRunParallel(env, &workers);
    CHECK(serial.valuesMatch);
    CHECK(parallel.valuesMatch);
    CHECK(parallel.systemBinds == serial.systemBinds);
    CHECK(parallel.particleBinds == serial.particleBinds);
    CHECK(parallel.scaleBinds == serial.scaleBinds);
    CHECK(parallel.systemInits == serial.systemInits);
    CHECK(parallel.systemInits == static_cast<uint32>(FlowParallelInstances));
    CHECK(parallel.particleInits == serial.particleInits);
    CHECK(serial.paired);
    CHECK(parallel.paired);
}

} // namespace rocks::plume_compiler_test::port_runtime_flow_test
