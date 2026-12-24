#include <PlumeTestFixtures/PlumeHostTimeSupport.h>

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Transform.h>
#include <Plume/PlumeLwcTile.h>
#include <Plume/PlumeLwcTileUpdateMode.h>
#include <Plume/PlumeResetMode.h>
#include <Plume/PlumeSimSeeds.h>
#include <Plume/PlumeSimulationHost.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>
#include <TestSupport/Test.h>

// PU5f2 warmup 시험이다(Docs/Design/Plume/08-Simulation/08.20-Pu5fTimeAndDeterminism.ko.md
// 8.20.3·8.20.5절). 활성 뒤 나이 0·tick 수 0·입자 = 같은 수 전진 결과(bit), AddInstance 처음 값,
// 인스턴스 override, ResetAll 다시 warmup, 처리기 안 활성 warmup과 미룬 알림, solo 자기 알림 안
// warmup, tile 재설정 warmup, 호스트 없는 묶음 거절을 본다.
namespace plume_warmup_tests_file {

using namespace rocks;
using namespace rocks::plume_host_time_test;

constexpr int32 OverrideTicks = 2;
constexpr int32 SingleTick = 1;
constexpr Vec3d WarmupOwnerVelocity = Vec3d(80.0, -20.0, 10.0);
constexpr double TileSize = static_cast<double>(PlumeLwcTileSize);
constexpr double StartTiles = 5.0;
constexpr double MovedTiles = 6.5;
constexpr float MovedTile = 7.0f;
constexpr float FrameStep = 1.0f / 64.0f;

void WarmSettings(HandSettings& hand) noexcept {
    hand.settings.warmupTickCount = WarmupTicks;
    hand.settings.warmupTickDelta = Step;
}

Transform At(double x) noexcept {
    Transform transform;
    transform.translation = Vec3d(x, 0.0, 0.0);
    return transform;
}

// 활성 warmup(8.20.3절): AddInstance 뒤 Running·나이 0·tick 수 0이고 이미터·입자는 warmup 없는
// 시스템에서 AdvanceSimulation(4, dt)한 결과와 bit로 같다. 생성 수는 AddInstance의 User 처음 값이라
// warmup이 그 값으로 돈다(PUD153). 인스턴스는 home에 남는다.
TEST(Plume_WarmupMatchesAdvance) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    HandSettings warm(data);
    WarmSettings(warm);
    HandSettings cold(data);
    PlumeSimulationHost warmHost;
    PlumeSystemBatch* warmHome = AddHostSystem(warmHost, warm.settings);
    PlumeInstanceSimSettings placed;
    placed.transform = At(100.0);
    PlumeSystemInstance* warmed = AddSpawning(*warmHome, placed);
    CHECK(warmed->Batch() == warmHome);
    CHECK(warmed->State() == PlumeSystemInstanceState::Running);
    CHECK(warmed->Age() == 0.0f);
    CHECK(warmed->TickCount() == 0);
    CHECK(warmed->Emitter(0).TickCount() == static_cast<uint32>(WarmupTicks));
    CHECK(warmed->Emitter(0).NumParticles() > 0);
    CHECK(warmed->GetTransform().translation == Vec3d(100.0, 0.0, 0.0));

    PlumeSimulationHost coldHost;
    PlumeSystemBatch* coldHome = AddHostSystem(coldHost, cold.settings);
    PlumeSystemInstance* advanced = AddSpawning(*coldHome, placed);
    REQUIRE(static_cast<bool>(coldHost.AdvanceSimulation(*advanced, WarmupTicks, Step)));
    CHECK(warmed->Emitter(0).TickCount() == advanced->Emitter(0).TickCount());
    CHECK(SameParticles(warmed->Emitter(0).Particles().CurrentData(),
                        advanced->Emitter(0).Particles().CurrentData()));

    // 다음 호스트 Tick은 나이 0에서 이어 간다.
    REQUIRE(static_cast<bool>(warmHost.Tick(Step)));
    CHECK(warmed->Age() == Step);
    CHECK(warmed->TickCount() == 1);
}

// override(8.20.3절): 수 0이면 warmup 없음, −1이면 시스템 값, 시스템 값이 없어도 override가 돈다.
// ResetAll은 다시 warmup한다.
TEST(Plume_WarmupOverrideAndReset) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    HandSettings warm(data);
    WarmSettings(warm);
    HandSettings cold(data);
    PlumeSimulationHost host;
    PlumeSystemBatch* warmHome = AddHostSystem(host, warm.settings);
    PlumeSystemBatch* coldHome = AddHostSystem(host, cold.settings);
    PlumeInstanceSimSettings none;
    none.warmupTickCount = 0;
    PlumeSystemInstance* skipped = AddSpawning(*warmHome, none);
    CHECK(skipped->State() == PlumeSystemInstanceState::PendingSpawn);
    CHECK(skipped->Emitter(0).TickCount() == 0u);

    PlumeInstanceSimSettings own;
    own.warmupTickCount = OverrideTicks;
    own.warmupTickDelta = Step;
    PlumeSystemInstance* overridden = AddSpawning(*coldHome, own);
    CHECK(overridden->State() == PlumeSystemInstanceState::Running);
    CHECK(overridden->Emitter(0).TickCount() == static_cast<uint32>(OverrideTicks));

    // 처음 소유자 속도는 이전 위치가 없는 첫 warmup tick의 Engine.Owner.Velocity다.
    PlumeInstanceSimSettings moving;
    moving.warmupTickCount = SingleTick;
    moving.warmupTickDelta = Step;
    moving.ownerVelocity = WarmupOwnerVelocity;
    PlumeSystemInstance* moved = AddSpawning(*coldHome, moving);
    CHECK(moved->HasPreviousLocation());
    CHECK(moved->Frame().ownerVelocity == Vec3(WarmupOwnerVelocity));

    PlumeSystemInstance* system = AddSpawning(*warmHome);
    REQUIRE(static_cast<bool>(host.Tick(Step)));
    REQUIRE(static_cast<bool>(host.Tick(Step)));
    CHECK(system->TickCount() == 2);
    REQUIRE(static_cast<bool>(system->Activate(PlumeResetMode::ResetAll)));
    CHECK(system->State() == PlumeSystemInstanceState::Running);
    CHECK(system->Age() == 0.0f);
    CHECK(system->TickCount() == 0);
    CHECK(system->Emitter(0).TickCount() == static_cast<uint32>(WarmupTicks));
    CHECK(system->Emitter(0).NumParticles() > 0);
}

// 인스턴스 설정 검사(PUD153): 선언에 없는 User 이름·형식 다름·warmup 수 −2·NaN 간격·NaN 변환·
// NaN 소유자 속도는 InvalidArgument다. 호스트 없는 묶음은 쓸 warmup이 있으면 WrongContext이고
// override 0이면 된다.
TEST(Plume_WarmupRejects) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    HandSettings warm(data);
    WarmSettings(warm);
    PlumeSimulationHost host;
    PlumeSystemBatch* home = AddHostSystem(host, warm.settings);
    const int32 value = 1;
    const float floatValue = 1.0f;
    const Span<const uint8> intBytes(reinterpret_cast<const uint8*>(&value), sizeof(value));
    const Span<const uint8> floatBytes(reinterpret_cast<const uint8*>(&floatValue),
                                       sizeof(floatValue));
    const PlumeSimUserParameter unknown[1] = {{"User.Missing", PlumeTypes::Int, intBytes}};
    const PlumeSimUserParameter mismatched[1] = {
        {"User.SpawnCount", PlumeTypes::Float, floatBytes}};
    PlumeInstanceSimSettings settings;
    settings.userValues = Span<const PlumeSimUserParameter>(unknown);
    CHECK(home->AddInstance(settings).Error() == ErrorCode::InvalidArgument);
    settings.userValues = Span<const PlumeSimUserParameter>(mismatched);
    CHECK(home->AddInstance(settings).Error() == ErrorCode::InvalidArgument);
    settings = {};
    settings.warmupTickCount = -2;
    CHECK(home->AddInstance(settings).Error() == ErrorCode::InvalidArgument);
    settings = {};
    settings.warmupTickDelta = platform::BitCast<float>(QuietNaNBits);
    CHECK(home->AddInstance(settings).Error() == ErrorCode::InvalidArgument);
    settings = {};
    settings.transform.translation = Vec3d(platform::BitCast<float>(QuietNaNBits), 0.0, 0.0);
    CHECK(home->AddInstance(settings).Error() == ErrorCode::InvalidArgument);
    settings = {};
    settings.ownerVelocity = Vec3d(platform::BitCast<float>(QuietNaNBits), 0.0, 0.0);
    CHECK(home->AddInstance(settings).Error() == ErrorCode::InvalidArgument);
    CHECK(home->PendingCount() == 0);
    CHECK(home->RunningCount() == 0);

    UniquePtr<PlumeSystemBatch> hostless = MakeBatch(warm.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    CHECK(hostless->AddInstance({}, stream).Error() == ErrorCode::WrongContext);
    CHECK(hostless->PendingCount() == 0);
    PlumeInstanceSimSettings off;
    off.warmupTickCount = 0;
    auto plain = hostless->AddInstance(off, stream);
    REQUIRE(static_cast<bool>(plain));
    CHECK(plain.Value()->State() == PlumeSystemInstanceState::PendingSpawn);
}

// 처리기 안 활성(8.20.3절 — PUD150): 호스트 Tick 중 완료 처리기가 Activate(ResetAll)하면 warmup이
// 돈다. warmup 첫 step에서 다시 끝난 알림은 처리기가 끝난 뒤로 미뤄져 한 번 남는다(같은 처리기를
// 겹쳐 부르지 않는다). 시스템이 첫 step의 시스템 스크립트에서 끝나므로 이미터는 tick하지 않는다
// (끝난 인스턴스는 이미터 tick을 건너뛴다 — 이미터 tick 수 0).
TEST(Plume_WarmupInsideHandler) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    HandSettings warm(data);
    WarmSettings(warm);
    PlumeSimulationHost host;
    PlumeSystemBatch* home = AddHostSystem(host, warm.settings);
    PlumeSystemInstance* instance = AddSpawning(*home);
    int32 calls = 0;
    int32 depth = 0;
    int32 maxDepth = 0;
    bool activated = false;
    uint32 warmedTicks = 0;
    instance->SetCompletionHandler(
        PlumeCompletionHandler::CreateLambda([&](PlumeSystemInstance& done, bool) noexcept {
            ++calls;
            ++depth;
            maxDepth = depth > maxDepth ? depth : maxDepth;
            if (calls == 1) {
                activated = static_cast<bool>(done.Activate(PlumeResetMode::ResetAll));
                warmedTicks = done.Emitter(0).TickCount();
            }

            --depth;
        }));
    SetUserState(*instance, PlumeExecutionState::Complete);
    REQUIRE(static_cast<bool>(host.Tick(Step)));
    CHECK(activated);
    CHECK(calls == 2);
    CHECK(maxDepth == 1);
    CHECK(warmedTicks == 0u);
    CHECK(instance->Batch() == home);
    CHECK(instance->IsComplete());
}

// solo 자기 알림 안 활성(8.20.3절): solo ManualTick의 완료 처리기가 Activate(ResetAll)하면 같은
// solo 묶음을 다시 tick해 warmup한다.
TEST(Plume_WarmupInsideSoloHandler) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    HandSettings warm(data);
    WarmSettings(warm);
    PlumeSimulationHost host;
    PlumeSystemBatch* home = AddHostSystem(host, warm.settings);
    PlumeSystemInstance* instance = AddSpawning(*home);
    REQUIRE(static_cast<bool>(host.SetSolo(*instance, true)));
    PlumeSystemBatch* solo = instance->Batch();
    int32 calls = 0;
    bool activated = false;
    instance->SetCompletionHandler(
        PlumeCompletionHandler::CreateLambda([&](PlumeSystemInstance& done, bool) noexcept {
            ++calls;
            SetUserState(done, PlumeExecutionState::Active);
            activated = static_cast<bool>(done.Activate(PlumeResetMode::ResetAll));
        }));
    SetUserState(*instance, PlumeExecutionState::Complete);
    REQUIRE(static_cast<bool>(host.ManualTick(*instance, Step)));
    CHECK(calls == 1);
    CHECK(activated);
    CHECK(instance->Batch() == solo);
    CHECK(instance->State() == PlumeSystemInstanceState::Running);
    CHECK(instance->Age() == 0.0f);
    CHECK(instance->TickCount() == 0);
    CHECK(instance->Emitter(0).TickCount() == static_cast<uint32>(WarmupTicks));
}

// tile 재설정 warmup(8.20.3절): ResetSimulation 모드에서 tile이 바뀐 Running 인스턴스는 판정 패스
// 뒤 warmup하고 같은 프레임에 모은다(나이 = 프레임 dt, tick 수 1, 이미터 tick = warmup 4 + 1).
TEST(Plume_WarmupAfterTileReset) {
    PlumeCompiledSystemData data;
    MakeSystem(data, HostOptions());
    HandSettings warm(data);
    WarmSettings(warm);
    warm.settings.lwcTileUpdateMode = PlumeLwcTileUpdateMode::ResetSimulation;
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeSimulationHost host;
    PlumeSystemBatch* home = AddHostSystem(host, warm.settings);
    PlumeInstanceSimSettings placed;
    placed.transform = At(StartTiles * TileSize);
    PlumeSystemInstance* instance = AddSpawning(*home, placed);
    CHECK(instance->LwcTile() == Vec3(static_cast<float>(StartTiles), 0.0f, 0.0f));
    REQUIRE(static_cast<bool>(host.Tick(FrameStep)));
    CHECK(instance->TickCount() == 1);
    REQUIRE(static_cast<bool>(instance->SetTransform(At(MovedTiles * TileSize))));
    REQUIRE(static_cast<bool>(host.Tick(FrameStep)));
    CHECK(instance->LwcTile() == Vec3(MovedTile, 0.0f, 0.0f));
    CHECK(instance->Batch() == home);
    CHECK(instance->State() == PlumeSystemInstanceState::Running);
    CHECK(home->RunningCount() == 1);
    CHECK(instance->TickCount() == 1);
    CHECK(instance->Age() == FrameStep);
    CHECK(instance->Emitter(0).TickCount() == static_cast<uint32>(WarmupTicks + 1));
}

} // namespace plume_warmup_tests_file
