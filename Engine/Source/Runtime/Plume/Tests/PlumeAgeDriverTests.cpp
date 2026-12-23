#include <PlumeTestFixtures/PlumeHostTimeSupport.h>

#include <Plume/PlumeAgeDriver.h>
#include <Plume/PlumeAgeUpdateMode.h>
#include <Plume/PlumeResetMode.h>
#include <Plume/PlumeSimulationHost.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>
#include <TestSupport/Test.h>

// PU5f3 나이 갱신·결정성 시험이다(Docs/Design/Plume/08-Simulation/
// 08.20-Pu5fTimeAndDeterminism.ko.md 8.20.4·8.20.5절).
// 방식 셋의 분기(앞으로·뒤로·작은 차·잠금·고정 틱·음수 원하는 나이·NoSeek 넷), 시간 배율, 문맥·인자
// 거절과 결정성(두 호스트·chunk 행 수·seek = 같은 시간 tick)을 본다.
namespace plume_age_driver_tests_file {

using namespace rocks;
using namespace rocks::plume_host_time_test;

constexpr float SeekStep = 1.0f / 16.0f;
constexpr float Quarter = 0.25f;
constexpr float Eighth = 0.125f;
constexpr float Tiny = 1.0f / 16384.0f; // 1e-4보다 작다
constexpr int32 DeterminismFrames = 8;
constexpr int32 SeekTicks = 8;

struct SoloInstance {
    explicit SoloInstance(const PlumeSystemSimSettings& settings,
                          const PlumeSimulationHostSettings& hostSettings = {}) noexcept
        : host(hostSettings) {
        home = AddHostSystem(host, settings);
        instance = AddSpawning(*home);
        Need(static_cast<bool>(host.SetSolo(*instance, true)), "Plume age driver solo failed");
    }

    PlumeSimulationHost host;
    PlumeSystemBatch* home = nullptr;
    PlumeSystemInstance* instance = nullptr;
};

PlumeAgeDriver Driver(PlumeAgeUpdateMode mode) noexcept {
    PlumeAgeDriver driver;
    driver.mode = mode;
    driver.seekDelta = SeekStep;
    driver.maxSimTime = 0.0f;
    return driver;
}

void Drive(SoloInstance& solo, PlumeAgeDriver& driver, float deltaTime = Step) noexcept {
    Need(static_cast<bool>(PlumeTickAgeDriver(solo.host, *solo.instance, driver, deltaTime)),
         "Plume age driver tick failed");
}

// TickDeltaTime: ManualTick(dt × 시간 배율).
TEST(Plume_AgeDriverTickDeltaTime) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    HandSettings hand(data);
    SoloInstance solo(hand.settings);
    PlumeAgeDriver driver = Driver(PlumeAgeUpdateMode::TickDeltaTime);
    driver.timeDilation = 0.5f;
    Drive(solo, driver);
    CHECK(solo.instance->Age() == Step * 0.5f);
    CHECK(solo.instance->TickCount() == 1);
}

// DesiredAge(8.20.1절 테이블): 앞으로는 seek step으로 MultiTick, 뒤로는 ResetAll 뒤 다시, 1e-4보다
// 작은 차는 무시, 잠금 거짓이고 차 ≤ step이면 ManualTick(차), 음수 원하는 나이는 재설정 뒤 0 step.
TEST(Plume_AgeDriverDesiredAge) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    HandSettings hand(data);
    SoloInstance solo(hand.settings);
    PlumeAgeDriver driver = Driver(PlumeAgeUpdateMode::DesiredAge);
    driver.SeekToDesiredAge(Quarter);
    CHECK(driver.seeking);
    Drive(solo, driver);
    CHECK(solo.instance->Age() == Quarter);
    CHECK(solo.instance->TickCount() == 4);
    CHECK(!driver.seeking);

    driver.SetDesiredAge(Quarter + Tiny);
    Drive(solo, driver);
    CHECK(solo.instance->TickCount() == 4);

    driver.SetDesiredAge(Eighth);
    Drive(solo, driver);
    CHECK(solo.instance->Age() == Eighth);
    CHECK(solo.instance->TickCount() == 2);

    driver.lockDesiredAgeDeltaTimeToSeekDelta = false;
    driver.SetDesiredAge(Eighth + Step);
    Drive(solo, driver);
    CHECK(solo.instance->Age() == Eighth + Step);
    CHECK(solo.instance->TickCount() == 3);

    driver.lockDesiredAgeDeltaTimeToSeekDelta = true;
    driver.SetDesiredAge(-1.0f);
    Drive(solo, driver);
    CHECK(solo.instance->Age() == 0.0f);
    CHECK(solo.instance->TickCount() == 0);
    CHECK(!driver.seeking);
}

// 고정 틱 시스템의 DesiredAge는 F step이다. 잠금 거짓이고 차 < F면 tick하지 않는다(UE와 같다).
TEST(Plume_AgeDriverDesiredAgeFixedTick) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    HandSettings hand(data);
    hand.settings.fixedTick = Eighth;
    SoloInstance solo(hand.settings);
    PlumeAgeDriver driver = Driver(PlumeAgeUpdateMode::DesiredAge);
    driver.SetDesiredAge(0.5f);
    Drive(solo, driver);
    CHECK(solo.instance->Age() == 0.5f);
    CHECK(solo.instance->TickCount() == 4);
    driver.lockDesiredAgeDeltaTimeToSeekDelta = false;
    driver.SetDesiredAge(0.5f + Step);
    Drive(solo, driver);
    CHECK(solo.instance->TickCount() == 4);
}

// DesiredAgeNoSeek: 5 step 안이면 ManualTick(min(차, 2 step)), 넘으면 ResetAll 뒤 ManualTick(step),
// 작은 음수는 무시, 큰 음수는 ResetAll 뒤 ManualTick(step). 끝에 마지막 원하는 나이를 둔다.
TEST(Plume_AgeDriverDesiredAgeNoSeek) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    HandSettings hand(data);
    SoloInstance solo(hand.settings);
    PlumeAgeDriver driver = Driver(PlumeAgeUpdateMode::DesiredAgeNoSeek);
    driver.SetDesiredAge(Step);
    Drive(solo, driver);
    CHECK(solo.instance->Age() == Step);
    CHECK(driver.lastHandledDesiredAge == Step);

    driver.SetDesiredAge(Step + Quarter);
    Drive(solo, driver);
    CHECK(solo.instance->Age() == Step + Eighth);
    CHECK(solo.instance->TickCount() == 2);

    driver.SetDesiredAge(4.0f);
    Drive(solo, driver);
    CHECK(solo.instance->Age() == SeekStep);
    CHECK(solo.instance->TickCount() == 1);

    driver.SetDesiredAge(4.0f - Step);
    Drive(solo, driver);
    CHECK(solo.instance->TickCount() == 1);
    CHECK(driver.lastHandledDesiredAge == 4.0f - Step);

    driver.SetDesiredAge(1.0f);
    Drive(solo, driver);
    CHECK(solo.instance->Age() == SeekStep);
    CHECK(solo.instance->TickCount() == 1);
}

// 거절(8.20.4절): solo 아님·지운 인스턴스는 WrongContext, 잘못된 driver 값·음수 dt는
// InvalidArgument(아무것도 바꾸지 않는다). 고정 틱 0이나 완료 인스턴스는 성공이고 아무것도 안 한다.
TEST(Plume_AgeDriverRejects) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    HandSettings hand(data);
    PlumeSimulationHost host;
    PlumeSystemBatch* home = AddHostSystem(host, hand.settings);
    PlumeSystemInstance* instance = AddSpawning(*home);
    PlumeAgeDriver driver = Driver(PlumeAgeUpdateMode::TickDeltaTime);
    CHECK(PlumeTickAgeDriver(host, *instance, driver, Step).Error() == ErrorCode::WrongContext);
    REQUIRE(static_cast<bool>(host.SetSolo(*instance, true)));
    const float nanFloat = platform::BitCast<float>(QuietNaNBits);
    CHECK(PlumeTickAgeDriver(host, *instance, driver, -Step).Error() == ErrorCode::InvalidArgument);
    CHECK(PlumeTickAgeDriver(host, *instance, driver, nanFloat).Error() ==
          ErrorCode::InvalidArgument);
    PlumeAgeDriver bad = driver;
    bad.seekDelta = 0.0f;
    CHECK(PlumeTickAgeDriver(host, *instance, bad, Step).Error() == ErrorCode::InvalidArgument);
    bad = driver;
    bad.timeDilation = -1.0f;
    CHECK(PlumeTickAgeDriver(host, *instance, bad, Step).Error() == ErrorCode::InvalidArgument);
    bad = driver;
    bad.desiredAge = nanFloat;
    CHECK(PlumeTickAgeDriver(host, *instance, bad, Step).Error() == ErrorCode::InvalidArgument);
    bad = driver;
    bad.maxSimTime = nanFloat;
    CHECK(PlumeTickAgeDriver(host, *instance, bad, Step).Error() == ErrorCode::InvalidArgument);
    CHECK(instance->TickCount() == 0);

    instance->Deactivate(true);
    CHECK(static_cast<bool>(PlumeTickAgeDriver(host, *instance, driver, Step)));
    CHECK(instance->Age() == 0.0f);

    hand.settings.fixedTick = 0.0f;
    PlumeSystemBatch* stopped = AddHostSystem(host, hand.settings);
    PlumeSystemInstance* frozen = AddSpawning(*stopped);
    CHECK(static_cast<bool>(PlumeTickAgeDriver(host, *frozen, driver, Step)));
    CHECK(frozen->State() == PlumeSystemInstanceState::PendingSpawn);
}

// 결정성(8.20.5절): 같은 설정 두 호스트는 N 프레임 뒤 bit로 같고, VM chunk 행 수를 바꿔도 같다.
TEST(Plume_DeterminismAcrossHostsAndChunks) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    HandSettings hand(data);
    const uint32 chunkRows[] = {128u, 8u, 64u};
    PlumeSimulationHostSettings baseSettings;
    baseSettings.vmOptions.chunkRows = chunkRows[0];
    PlumeSimulationHost baseline(baseSettings);
    PlumeSystemInstance* reference = AddSpawning(*AddHostSystem(baseline, hand.settings));
    for (int32 frame = 0; frame < DeterminismFrames; ++frame) {
        REQUIRE(static_cast<bool>(baseline.Tick(Step)));
    }

    REQUIRE(reference->Emitter(0).NumParticles() > 0);
    for (const uint32 rows : chunkRows) {
        PlumeSimulationHostSettings settings;
        settings.vmOptions.chunkRows = rows;
        PlumeSimulationHost host(settings);
        PlumeSystemInstance* instance = AddSpawning(*AddHostSystem(host, hand.settings));
        for (int32 frame = 0; frame < DeterminismFrames; ++frame) {
            REQUIRE(static_cast<bool>(host.Tick(Step)));
        }

        CHECK(SameInstance(*instance, *reference));
    }
}

// DesiredAge seek(maxSimTime 0) = 같은 시간 TickDeltaTime tick(bit — 둘 다 solo에서 시작, 시스템은
// 시간 단계 값·엔진 dt·Engine.Time을 읽지 않는다).
TEST(Plume_SeekMatchesTicks) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    HandSettings hand(data);
    SoloInstance seeking(hand.settings);
    SoloInstance ticking(hand.settings);
    PlumeAgeDriver seek = Driver(PlumeAgeUpdateMode::DesiredAge);
    seek.seekDelta = Step;
    seek.SeekToDesiredAge(static_cast<float>(SeekTicks) * Step);
    Drive(seeking, seek);
    CHECK(!seek.seeking);
    PlumeAgeDriver tick = Driver(PlumeAgeUpdateMode::TickDeltaTime);
    for (int32 index = 0; index < SeekTicks; ++index) {
        Drive(ticking, tick, Step);
    }

    CHECK(seeking.instance->TickCount() == SeekTicks);
    CHECK(SameInstance(*seeking.instance, *ticking.instance));
}

} // namespace plume_age_driver_tests_file
