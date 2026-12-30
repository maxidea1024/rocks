#include "PlumePortRuntimeRig.h"

#include <TestSupport/Test.h>

// PU8d1 포트 실행 시험이다(Docs/Design/Plume/09-DataPorts/09.10-Pu8dPortRuntime.ko.md 9.10.9절): 손
// 그래프 시스템(시스템 갱신·입자 생성·갱신이 Tick·Fixture 포트 함수를 부름)을 컴파일 → 결과 형식
// 쓰기 → 읽기 → PlumeSimulationHost로 돌린다. 실행 객체는 시험이 만든 기록 객체다: 이미터·시스템
// 공유·인스턴스별 결합과 값, 인스턴스 데이터 수명(0 채움·정렬·해제 짝), tick 앞뒤·재초기화, 초기화·
// 결합 실패의 인스턴스 완료, tick 그룹 교집합, 포트 테이블·User 포트 검사와 바꾸기.
namespace rocks::plume_compiler_test::port_runtime_test {

TEST(PlumePortRuntime_Bindings) {
    // 인스턴스 둘: 시스템 갱신 Tick은 인스턴스별 결합(행 = 인스턴스 — 초기화 번호가 인스턴스마다
    // 다르다), Fixture는 공유 결합 한 번(data null), 입자 스크립트는 인스턴스마다 결합한다. tick
    // 앞뒤는 인스턴스·근원마다 프레임에 한 번, 값은 그 프레임의 앞 tick 수다. 호스트가 없어지면
    // 초기화마다 해제 한 번이다.
    PortScriptEnv env;
    RuntimeLog systemLog;
    RuntimeLog particleLog;
    RuntimeLog scaleLog;
    const LogSettings settings;
    const LogRuntime system(systemLog, settings);
    const LogRuntime particle(particleLog, settings);
    const ScaleRuntime scale(scaleLog, false);
    {
        RuntimeScene scene(env);
        BindingScene(scene);
        RuntimeRun run(env, scene);
        REQUIRE(run.data.portSources.Size() == 5);
        auto batch = run.Add(run.Pick(&system, &particle, &scale));
        REQUIRE(static_cast<bool>(batch));
        // 공유 결합은 Create에서 한 번이다.
        CHECK(scaleLog.binds == 1);
        CHECK(scaleLog.nullBinds == 1);
        PlumeSystemInstance* first = RuntimeRun::Instance(*batch.Value());
        PlumeSystemInstance* second = RuntimeRun::Instance(*batch.Value());
        CHECK(systemLog.inits == 2);
        CHECK(particleLog.inits == 4);
        CHECK(systemLog.binds == 2);
        CHECK(particleLog.binds == 4);
        // 입자 생성 Fixture Scale은 인스턴스마다 data null로 결합한다.
        CHECK(scaleLog.binds == 3);
        CHECK(scaleLog.nullBinds == 3);
        for (int32 frame = 1; frame <= RuntimeFrames; ++frame) {
            run.Tick();
            CHECK(run.SystemFloat(*first, "System.F0") == 1.0f);
            CHECK(run.SystemFloat(*second, "System.F0") == 2.0f);
            CHECK(run.SystemFloat(*first, "System.F1") == RuntimeScaleInput * RuntimeScale);
            CHECK(run.SystemFloat(*second, "System.F1") == RuntimeScaleInput * RuntimeScale);
            CHECK(run.AllParticles(*first, "Particles.X0", static_cast<float>(frame)));
            CHECK(run.AllParticles(*second, "Particles.X0", static_cast<float>(frame)));
            CHECK(run.AllParticles(*first, "Particles.X1", RuntimeScaleInput * RuntimeScale));
        }

        const auto frames = static_cast<uint32>(RuntimeFrames);
        CHECK(systemLog.preTicks == 2 * frames);
        CHECK(systemLog.postTicks == 2 * frames);
        CHECK(particleLog.preTicks == 4 * frames);
        CHECK(particleLog.postTicks == 4 * frames);
        CHECK(systemLog.destroys == 0);
        CHECK(particleLog.destroys == 0);
        // 결합은 다시 하지 않았다.
        CHECK(systemLog.binds == 2);
        CHECK(scaleLog.binds == 3);
        // 인스턴스 하나를 빼면 그 데이터만 해제한다.
        REQUIRE(batch.Value()->RemoveInstance(second).IsOk());
        CHECK(systemLog.destroys == 1);
        CHECK(particleLog.destroys == 2);
        run.Tick();
        CHECK(run.SystemFloat(*first, "System.F0") == 1.0f);
    }

    CHECK(Paired(systemLog));
    CHECK(Paired(particleLog));
    CHECK(systemLog.nullBinds == 0);
    CHECK(particleLog.nullBinds == 0);
}

TEST(PlumePortRuntime_Reinit) {
    // 앞 tick이 두 번마다 재초기화를 요청한다: 그 근원만 해제 → 0 채움 → 초기화, 결합은 다시
    // 만든다. 값은 1, 0, 1, 0, …(재초기화한 프레임은 새 데이터의 0)이다. 다른 근원은 그대로다.
    PortScriptEnv env;
    RuntimeLog systemLog;
    RuntimeLog particleLog;
    RuntimeLog scaleLog;
    LogSettings every;
    every.reinitEvery = 2;
    const LogRuntime system(systemLog, LogSettings());
    const LogRuntime particle(particleLog, every);
    const ScaleRuntime scale(scaleLog, false);
    {
        RuntimeScene scene(env);
        BindingScene(scene);
        RuntimeRun run(env, scene);
        auto batch = run.Add(run.Pick(&system, &particle, &scale));
        REQUIRE(static_cast<bool>(batch));
        PlumeSystemInstance* instance = RuntimeRun::Instance(*batch.Value());
        for (int32 frame = 1; frame <= RuntimeFrames + 1; ++frame) {
            run.Tick();
            const float expected = frame % 2 == 0 ? 0.0f : 1.0f;
            CHECK(run.AllParticles(*instance, "Particles.X0", expected));
            CHECK(run.SystemFloat(*instance, "System.F0") == 1.0f);
        }

        // 근원 둘 × (처음 + 재초기화 둘).
        CHECK(particleLog.inits == 6);
        CHECK(particleLog.destroys == 4);
        CHECK(systemLog.inits == 1);
        CHECK(systemLog.destroys == 0);
        // 재초기화마다 모든 결합을 다시 만든다(입자 근원 둘 × 3번, 시스템 1 × 3번).
        CHECK(particleLog.binds == 6);
        CHECK(systemLog.binds == 3);
    }

    CHECK(Paired(systemLog));
    CHECK(Paired(particleLog));
}

TEST(PlumePortRuntime_ReinitFailureEmptiesBatch) {
    // 하나뿐인 인스턴스가 앞 tick 재초기화에 실패하면 묶음이 빈 채로 그 프레임을 끝낸다(시스템
    // 스크립트를 돌지 않고 tick 수도 그대로 — 9.10.6절). 다음 프레임도 빈 묶음으로 넘어간다.
    PortScriptEnv env;
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    RuntimeLog systemLog;
    RuntimeLog particleLog;
    RuntimeLog scaleLog;
    LogSettings failing;
    failing.reinitEvery = 2;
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
        instance->SetCompletionHandler(PlumeCompletionHandler::CreateLambda(
            [&](PlumeSystemInstance&, bool) noexcept { ++completions; }));
        run.Tick();
        REQUIRE(!instance->IsComplete());
        const uint32 ticked = batch.Value()->TickCount();
        const uint32 before = logs.Count(LogLevel::Error, InitTemplate);
        run.Tick();
        CHECK(instance->IsComplete());
        CHECK(completions == 1);
        CHECK(batch.Value()->TickCount() == ticked);
        CHECK(logs.Count(LogLevel::Error, InitTemplate) == before + 1);
        // 첫 근원의 재초기화에서 멈춘다(둘째 근원은 그 프레임 앞 tick을 받지 않는다).
        CHECK(particleLog.initFailures == 1);
        CHECK(particleLog.inits == 2);
        CHECK(Paired(particleLog));
        CHECK(Paired(systemLog));
        run.Tick();
        CHECK(batch.Value()->TickCount() == ticked);
        CHECK(!batch.Value()->IsDisabled());
    }

    CHECK(Paired(systemLog));
    CHECK(Paired(particleLog));
}

TEST(PlumePortRuntime_InitFailure) {
    // 초기화 실패: 인스턴스는 활성 뒤 완료로 끝나고(활성마다 Error 로그 하나, 처리기가 있으면 바깥
    // 완료 알림 한 번 — UE Complete(true)) 실패한 근원은 해제하지 않는다. 먼저 초기화한 근원은
    // 곧바로 해제한다.
    PortScriptEnv env;
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    RuntimeLog systemLog;
    RuntimeLog particleLog;
    RuntimeLog scaleLog;
    LogSettings failing;
    failing.failInit = true;
    const LogRuntime system(systemLog, LogSettings());
    const LogRuntime particle(particleLog, failing);
    const ScaleRuntime scale(scaleLog, false);
    {
        RuntimeScene scene(env);
        BindingScene(scene);
        RuntimeRun run(env, scene);
        auto batch = run.Add(run.Pick(&system, &particle, &scale));
        REQUIRE(static_cast<bool>(batch));
        // 처음 활성(AddInstance 안)에서 초기화가 실패한다: 인스턴스는 만들어지고 이미 끝났다.
        const uint32 before = logs.Count(LogLevel::Error, InitTemplate);
        PlumeSystemInstance* instance = RuntimeRun::Instance(*batch.Value());
        CHECK(instance->IsComplete());
        CHECK(logs.Count(LogLevel::Error, InitTemplate) == before + 1);
        CHECK(particleLog.initFailures == 1);
        CHECK(particleLog.inits == 0);
        CHECK(Paired(systemLog));
        // 처리기를 둔 뒤 다시 활성하면 다시 실패하고 바깥 완료 알림이 한 번 간다(재설정은 성공).
        int32 completions = 0;
        bool completedExternally = false;
        instance->SetCompletionHandler(
            PlumeCompletionHandler::CreateLambda([&](PlumeSystemInstance&, bool external) noexcept {
                ++completions;
                completedExternally = external;
            }));
        CHECK(static_cast<bool>(instance->Activate(PlumeResetMode::ReInit)));
        CHECK(instance->IsComplete());
        CHECK(completions == 1);
        CHECK(completedExternally);
        CHECK(logs.Count(LogLevel::Error, InitTemplate) == before + 2);
        CHECK(particleLog.initFailures == 2);
        CHECK(particleLog.inits == 0);
        CHECK(Paired(systemLog));
        run.Tick();
        // 실패한 인스턴스에는 tick도 결합도 없다.
        CHECK(particleLog.binds == 0);
        CHECK(particleLog.preTicks == 0);
    }

    CHECK(Paired(systemLog));
    CHECK(particleLog.destroys == 0);
}

TEST(PlumePortRuntime_BindFailure) {
    // 인스턴스별 결합 실패: 인스턴스가 끝나고 초기화한 모든 근원을 해제한다(Error 로그 하나).
    PortScriptEnv env;
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    {
        RuntimeLog systemLog;
        RuntimeLog particleLog;
        RuntimeLog scaleLog;
        LogSettings failing;
        failing.failBind = true;
        const LogRuntime system(systemLog, failing);
        const LogRuntime particle(particleLog, LogSettings());
        const ScaleRuntime scale(scaleLog, false);
        {
            RuntimeScene scene(env);
            BindingScene(scene);
            RuntimeRun run(env, scene);
            auto batch = run.Add(run.Pick(&system, &particle, &scale));
            REQUIRE(static_cast<bool>(batch));
            const uint32 before = logs.Count(LogLevel::Error, BindTemplate);
            PlumeSystemInstance* instance = RuntimeRun::Instance(*batch.Value());
            run.Tick();
            CHECK(instance->IsComplete());
            CHECK(logs.Count(LogLevel::Error, BindTemplate) == before + 1);
            CHECK(systemLog.inits == 1);
            CHECK(Paired(systemLog));
            CHECK(Paired(particleLog));
        }

        CHECK(Paired(systemLog));
        CHECK(Paired(particleLog));
    }

    // 공유 결합 실패: AddSystem이 실패한다(그 오류 — 묶음을 만들지 않는다).
    {
        RuntimeLog systemLog;
        RuntimeLog particleLog;
        RuntimeLog scaleLog;
        const LogRuntime system(systemLog, LogSettings());
        const LogRuntime particle(particleLog, LogSettings());
        const ScaleRuntime scale(scaleLog, true);
        RuntimeScene scene(env);
        BindingScene(scene);
        RuntimeRun run(env, scene);
        const uint32 before = logs.Count(LogLevel::Error, SharedBindTemplate);
        auto batch = run.Add(run.Pick(&system, &particle, &scale));
        CHECK((!batch && batch.Error() == ErrorCode::NotFound));
        CHECK(logs.Count(LogLevel::Error, SharedBindTemplate) == before + 1);
        CHECK(systemLog.inits == 0);
    }
}

TEST(PlumePortRuntime_TickGroups) {
    // 인스턴스 tick 그룹은 TickGroups bit 근원 요구의 교집합이다(first 최대·last 최소). 데이터가
    // 없으면(끝난 인스턴스) 제한 없음이다.
    PortScriptEnv env;
    RuntimeLog systemLog;
    RuntimeLog particleLog;
    RuntimeLog scaleLog;
    LogSettings systemGroups;
    systemGroups.groups =
        PlumePortTickGroups{.first = RuntimeSystemFirst, .last = RuntimeSystemLast};
    LogSettings particleGroups;
    particleGroups.groups =
        PlumePortTickGroups{.first = RuntimeParticleFirst, .last = NumericLimits<uint32>::Max()};
    const LogRuntime system(systemLog, systemGroups);
    const LogRuntime particle(particleLog, particleGroups);
    const ScaleRuntime scale(scaleLog, false);
    RuntimeScene scene(env);
    BindingScene(scene);
    RuntimeRun run(env, scene);
    auto batch = run.Add(run.Pick(&system, &particle, &scale));
    REQUIRE(static_cast<bool>(batch));
    PlumeSystemInstance* instance = RuntimeRun::Instance(*batch.Value());
    const PlumePortTickGroups groups = instance->PortTickGroups();
    CHECK(groups.first == RuntimeParticleFirst);
    CHECK(groups.last == RuntimeSystemLast);
    instance->Deactivate(true);
    const PlumePortTickGroups none = instance->PortTickGroups();
    CHECK(none.first == 0);
    CHECK(none.last == NumericLimits<uint32>::Max());
}

TEST(PlumePortRuntime_Table) {
    // 포트 테이블 검사: 수가 근원 수와 다름·Object 근원 null·User 근원 자리에 객체면
    // InvalidArgument.
    PortScriptEnv env;
    RuntimeLog log;
    const LogRuntime runtime(log, LogSettings());
    const ScaleRuntime scale(log, false);
    RuntimeScene scene(env);
    BindingScene(scene);
    scene.SystemUserTick("User.T", "System.F2");
    const PlumeUserParameterDecl users[] = {{env.Intern("User.T"), env.ports.tick}};
    RuntimeRun run(env, scene, users);
    RuntimeTable table = run.Pick(&runtime, &runtime, &scale);
    RuntimeTable shorter = table;
    shorter.count -= 1;
    auto rejected = run.Add(shorter);
    CHECK((!rejected && rejected.Error() == ErrorCode::InvalidArgument));
    usize user = RuntimeMaxSources;
    usize object = RuntimeMaxSources;
    for (usize index = 0; index < run.data.portSources.Size(); ++index) {
        if (run.data.portSources[index].kind == PlumePortSourceKind::User) {
            user = index;
        } else {
            object = index;
        }
    }

    REQUIRE(user < RuntimeMaxSources);
    REQUIRE(object < RuntimeMaxSources);
    RuntimeTable filled = table;
    filled.entries[user] = &runtime;
    rejected = run.Add(filled);
    CHECK((!rejected && rejected.Error() == ErrorCode::InvalidArgument));
    RuntimeTable missing = table;
    missing.entries[object] = nullptr;
    rejected = run.Add(missing);
    CHECK((!rejected && rejected.Error() == ErrorCode::InvalidArgument));
    CHECK(static_cast<bool>(run.Add(table)));
    CHECK(log.inits == 0);
}

TEST(PlumePortRuntime_UserPorts) {
    // User 근원: 인스턴스 userPorts가 객체를 준다(수·null 검사). SetUserPorts는 실행 중이면 ReInit
    // 재설정으로 옛 객체(초기화 기록)를 해제하고 새 객체로 초기화한다. 일시정지면 그 자리에서
    // 포트만 다시 만든다(일시정지 그대로). 끝나면 초기화마다 해제 한 번이다.
    PortScriptEnv env;
    RuntimeLog objectLog;
    RuntimeLog firstLog;
    RuntimeLog secondLog;
    RuntimeLog scaleLog;
    LogSettings secondSettings;
    secondSettings.initBase = RuntimeSecondBase;
    const LogRuntime object(objectLog, LogSettings());
    const LogRuntime first(firstLog, LogSettings());
    const LogRuntime second(secondLog, secondSettings);
    const ScaleRuntime scale(scaleLog, false);
    {
        RuntimeScene scene(env);
        BindingScene(scene);
        scene.SystemUserTick("User.T", "System.F2");
        const PlumeUserParameterDecl users[] = {{env.Intern("User.T"), env.ports.tick}};
        RuntimeRun run(env, scene, users);
        auto batch = run.Add(run.Pick(&object, &object, &scale));
        REQUIRE(static_cast<bool>(batch));
        PlumeInstanceSimSettings wrong;
        auto missing = batch.Value()->AddInstance(wrong);
        CHECK((!missing && missing.Error() == ErrorCode::InvalidArgument));
        const PlumePortRuntime* nulls[] = {nullptr};
        wrong.userPorts = nulls;
        auto nullUser = batch.Value()->AddInstance(wrong);
        CHECK((!nullUser && nullUser.Error() == ErrorCode::InvalidArgument));
        const PlumePortRuntime* firstPorts[] = {&first};
        PlumeSystemInstance* instance = RuntimeRun::Instance(*batch.Value(), firstPorts);
        run.Tick();
        CHECK(run.SystemFloat(*instance, "System.F2") == 1.0f);
        CHECK(firstLog.inits == 1);
        const PlumePortRuntime* secondPorts[] = {&second};
        const PlumePortRuntime* tooMany[] = {&second, &first};
        auto many = instance->SetUserPorts(tooMany);
        CHECK((!many && many.Error() == ErrorCode::InvalidArgument));
        auto nullSet = instance->SetUserPorts(nulls);
        CHECK((!nullSet && nullSet.Error() == ErrorCode::InvalidArgument));
        // 검사 실패는 아무것도 바꾸지 않는다.
        CHECK(firstLog.destroys == 0);
        REQUIRE(instance->SetUserPorts(secondPorts).IsOk());
        CHECK(firstLog.destroys == 1);
        CHECK(secondLog.inits == 1);
        run.Tick();
        CHECK(run.SystemFloat(*instance, "System.F2") == static_cast<float>(RuntimeSecondBase + 1));
        // 일시정지 중 바꾸기: 상태는 그대로, 포트만 새 객체다.
        REQUIRE(instance->SetPaused(true).IsOk());
        REQUIRE(instance->SetUserPorts(firstPorts).IsOk());
        CHECK(instance->IsPaused());
        CHECK(secondLog.destroys == 1);
        CHECK(firstLog.inits == 2);
        REQUIRE(instance->SetPaused(false).IsOk());
        run.Tick();
        CHECK(run.SystemFloat(*instance, "System.F2") == 2.0f);
        // 끄는 중인 인스턴스: ReInit이 요청을 Active로 되돌린다.
        instance->Deactivate(false);
        CHECK(instance->RequestedExecutionState() != PlumeExecutionState::Active);
        REQUIRE(instance->SetUserPorts(firstPorts).IsOk());
        CHECK(instance->RequestedExecutionState() == PlumeExecutionState::Active);
        CHECK(firstLog.destroys == 2);
        CHECK(firstLog.inits == 3);
        // 끝난 인스턴스: 객체만 바꾸고 다음 활성이 새 객체로 초기화한다.
        instance->Deactivate(true);
        CHECK(firstLog.destroys == 3);
        REQUIRE(instance->SetUserPorts(secondPorts).IsOk());
        CHECK(secondLog.inits == 1);
        REQUIRE(instance->Activate(PlumeResetMode::ResetAll).IsOk());
        CHECK(secondLog.inits == 2);
    }

    CHECK(Paired(objectLog));
    CHECK(Paired(firstLog));
    CHECK(Paired(secondLog));
}

TEST(PlumePortRuntime_Rows) {
    // 시스템 스크립트 인스턴스별 결합의 행 → 인스턴스: 8행 chunk에 인스턴스 열(chunk 둘)이 자기
    // 초기화 번호를 읽고, 다음 프레임에 더한 둘은 생성 행 실행(첫 행 = 기존 행 수)에서도 자기
    // 값이다.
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
        RuntimeRun run(env, scene, Span<const PlumeUserParameterDecl>(), RuntimeSmallChunk);
        auto batch = run.Add(run.Pick(&system, &particle, &scale));
        REQUIRE(static_cast<bool>(batch));
        PlumeSystemInstance* instances[RuntimeAllInstances] = {};
        for (usize index = 0; index < RuntimeManyInstances; ++index) {
            instances[index] = RuntimeRun::Instance(*batch.Value());
        }

        run.Tick();
        for (usize index = RuntimeManyInstances; index < RuntimeAllInstances; ++index) {
            instances[index] = RuntimeRun::Instance(*batch.Value());
        }

        run.Tick();
        for (usize index = 0; index < RuntimeAllInstances; ++index) {
            CHECK(run.SystemFloat(*instances[index], "System.F0") == static_cast<float>(index + 1));
            CHECK(run.SystemFloat(*instances[index], "System.F1") ==
                  RuntimeScaleInput * RuntimeScale);
        }
    }

    CHECK(Paired(systemLog));
    CHECK(Paired(particleLog));
}

TEST(PlumePortRuntime_PausedAndWarmup) {
    // 일시정지 인스턴스는 앞·뒤 tick이 없다. warmup은 걸음마다 앞·뒤 tick을 한 번씩 부르고(solo
    // 묶음으로 옮겨 돌아도 데이터·결합은 인스턴스와 같이 간다) 첫 프레임 값은 warmup 수 + 1이다.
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
        PlumeSystemInstance* paused = RuntimeRun::Instance(*batch.Value());
        run.Tick();
        CHECK(systemLog.preTicks == 1);
        REQUIRE(paused->SetPaused(true).IsOk());
        run.Tick();
        CHECK(systemLog.preTicks == 1);
        CHECK(systemLog.postTicks == 1);
        REQUIRE(paused->SetPaused(false).IsOk());
        run.Tick();
        CHECK(systemLog.preTicks == 2);
        CHECK(run.SystemFloat(*paused, "System.F0") == 1.0f);

        PlumeInstanceSimSettings settings;
        settings.warmupTickCount = RuntimeWarmupTicks;
        settings.warmupTickDelta = RuntimeDelta;
        const uint32 before = systemLog.preTicks;
        const uint32 bindsBefore = systemLog.binds;
        auto added = batch.Value()->AddInstance(settings);
        REQUIRE(static_cast<bool>(added));
        PlumeSystemInstance* warmed = added.Value();
        CHECK(systemLog.preTicks == before + static_cast<uint32>(RuntimeWarmupTicks));
        CHECK(systemLog.postTicks == before + static_cast<uint32>(RuntimeWarmupTicks));
        // solo 옮기기는 다시 결합하지 않는다(초기화 때 한 번).
        CHECK(systemLog.binds == bindsBefore + 1);
        run.Tick();
        CHECK(
            run.AllParticles(*warmed, "Particles.X0", static_cast<float>(RuntimeWarmupTicks + 1)));
        CHECK(run.SystemFloat(*warmed, "System.F0") == 2.0f);
        CHECK(systemLog.badData == 0);
    }

    CHECK(Paired(systemLog));
    CHECK(Paired(particleLog));
}

TEST(PlumePortRuntime_FrameEnd) {
    // 09.22-Pu8g5CollisionQueryPort.ko.md 9.22.4절: RunPortFrameEnd는 flag FrameEnd 근원(Tick 포트
    // — 시스템 1·입자 2)을 인스턴스마다 한 번 부른다. 생성 대기(Tick 전)·일시정지·solo 인스턴스도
    // 받고, 지운·완료·Disabled 인스턴스는 받지 않는다. 호스트 Tick 안(Busy)이나 전진 안이면
    // WrongContext이고 부르지 않는다. Scale(FrameEnd 없는 Fixture 포트) 근원이 함께 있어도 Tick
    // 근원만 받는다.
    PortScriptEnv env;
    RuntimeLog systemLog;
    RuntimeLog particleLog;
    RuntimeLog scaleLog;
    LogRuntime system(systemLog, LogSettings());
    const LogRuntime particle(particleLog, LogSettings());
    const ScaleRuntime scale(scaleLog, false);
    {
        RuntimeScene scene(env);
        BindingScene(scene);
        RuntimeRun run(env, scene);
        auto batch = run.Add(run.Pick(&system, &particle, &scale));
        REQUIRE(static_cast<bool>(batch));
        PlumeSystemInstance* first = RuntimeRun::Instance(*batch.Value());
        PlumeSystemInstance* second = RuntimeRun::Instance(*batch.Value());
        // 생성 대기 인스턴스 둘도 받는다.
        REQUIRE(run.host.RunPortFrameEnd().IsOk());
        CHECK(systemLog.frameEnds == 2);
        CHECK(particleLog.frameEnds == 4);
        run.Tick();
        REQUIRE(run.host.RunPortFrameEnd().IsOk());
        CHECK(systemLog.frameEnds == 4);
        CHECK(particleLog.frameEnds == 8);
        // 일시정지 인스턴스도 받는다.
        REQUIRE(second->SetPaused(true).IsOk());
        REQUIRE(run.host.RunPortFrameEnd().IsOk());
        CHECK(systemLog.frameEnds == 6);
        CHECK(particleLog.frameEnds == 12);
        REQUIRE(second->SetPaused(false).IsOk());
        // solo 묶음의 인스턴스도 받는다.
        REQUIRE(run.host.SetSolo(*first, true).IsOk());
        REQUIRE(run.host.RunPortFrameEnd().IsOk());
        CHECK(systemLog.frameEnds == 8);
        REQUIRE(run.host.SetSolo(*first, false).IsOk());
        // 지운 인스턴스는 데이터가 없어 받지 않는다.
        REQUIRE(batch.Value()->RemoveInstance(second).IsOk());
        REQUIRE(run.host.RunPortFrameEnd().IsOk());
        CHECK(systemLog.frameEnds == 9);
        CHECK(particleLog.frameEnds == 18);
        // 호스트 Tick 안과 전진(AdvanceSimulation — step 사이) 안에서는 WrongContext이고 아무것도
        // 부르지 않는다.
        system.ProbeFrameEnd(&run.host);
        run.Tick();
        CHECK(systemLog.probeError == ErrorCode::WrongContext);
        systemLog.probeError = ErrorCode::None;
        REQUIRE(run.host.AdvanceSimulation(*first, 2, RuntimeDelta).IsOk());
        system.ProbeFrameEnd(nullptr);
        CHECK(systemLog.probeError == ErrorCode::WrongContext);
        CHECK(systemLog.frameEnds == 9);
        CHECK(particleLog.frameEnds == 18);
        // 완료(곧바로 비활성)·Disabled 인스턴스는 포트 데이터를 놓아 받지 않는다. 새 인스턴스(생성
        // 대기)는 받는다.
        first->Deactivate(true);
        REQUIRE(first->IsComplete());
        PlumeSystemInstance* third = RuntimeRun::Instance(*batch.Value());
        REQUIRE(run.host.RunPortFrameEnd().IsOk());
        CHECK(systemLog.frameEnds == 10);
        CHECK(particleLog.frameEnds == 20);
        third->SetRequestedExecutionState(PlumeExecutionState::Disabled);
        REQUIRE(third->IsComplete());
        REQUIRE(run.host.RunPortFrameEnd().IsOk());
        CHECK(systemLog.frameEnds == 10);
        CHECK(particleLog.frameEnds == 20);
    }

    CHECK(Paired(systemLog));
    CHECK(Paired(particleLog));
}

} // namespace rocks::plume_compiler_test::port_runtime_test
