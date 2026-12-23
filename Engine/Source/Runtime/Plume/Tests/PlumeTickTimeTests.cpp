#include <PlumeTestFixtures/PlumeHandSystem.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Plume/PlumeBatchTickArgs.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumeResetMode.h>
#include <Plume/PlumeSimSeeds.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>
#include <TestSupport/Test.h>

#include "../Private/PlumeTickMath.h"

// PU5f1 묶음 시간 시험이다(Docs/Design/Plume/08-Simulation/08.20-Pu5fTimeAndDeterminism.ko.md
// 8.20.2·8.20.5절). 고정 틱 budget·substep·상한, 최대 dt clamp와 비율, 건너뛰기, step 값(모으기가
// 쓰는 Engine.System 시간 단계 값), 잘못된 인자를 본다. 값은 2의 거듭제곱이라 float 오차가 없다.
namespace plume_tick_time_tests_file {

using namespace rocks;
using namespace plume_hand_test;

constexpr float Fixed = 0.25f;
constexpr float Eighth = 0.125f;
constexpr float Sixteenth = 0.0625f;
constexpr float Half = 0.5f;
constexpr float ThreeAndHalfFixed = 0.875f; // 3.5 × Fixed
constexpr float ThreeSixteenths = 0.1875f;
constexpr float TinyFixed = 1.0e-9f;
constexpr int32 SubstepCap = 2;
constexpr int32 DefaultSubstepCap = 100;

HandOptions TimeOptions() noexcept {
    HandOptions options;
    options.spawnInfo = true;
    return options;
}

PlumeBatchTickArgs TimeArgs(float deltaTime) noexcept {
    PlumeBatchTickArgs args;
    args.worldDeltaTime = deltaTime;
    args.deltaTime = deltaTime;
    return args;
}

void TickArgs(PlumeSystemBatch& batch, const PlumeBatchTickArgs& args) noexcept {
    Need(static_cast<bool>(batch.Tick(args)), "Plume tick time test tick failed");
}

void TickBy(PlumeSystemBatch& batch, float deltaTime) noexcept {
    TickArgs(batch, TimeArgs(deltaTime));
}

bool StepIs(const PlumeSystemInstance& instance, int32 number, int32 count, float fraction,
            float deltaTime, float worldDeltaTime) noexcept {
    const PlumeEngineFrame& frame = instance.Frame();
    return frame.systemCurrentTimeStep == number && frame.systemNumTimeSteps == count &&
           Bits(frame.systemTimeStepFraction) == Bits(fraction) &&
           Bits(frame.deltaTime) == Bits(deltaTime) &&
           Bits(frame.worldDeltaTime) == Bits(worldDeltaTime);
}

// UE 수학 규칙(8.20.2절): Fmod는 |y| ≤ 1e-8이면 0(UE FMath::Fmod), 아니면 x 부호의 나머지다.
// floor 변환은 NaN 0, int32 범위 밖은 끝값이다.
TEST(Plume_TickMathRules) {
    CHECK(plume_tick::UeFmod(1.0f, TinyFixed) == 0.0f);
    CHECK(plume_tick::UeFmod(1.0f, -TinyFixed) == 0.0f);
    CHECK(plume_tick::UeFmod(1.0625f, Fixed) == Sixteenth);
    CHECK(plume_tick::UeFmod(-0.75f, Half) == -Fixed);
    CHECK(plume_tick::FloorToIntSaturate(platform::BitCast<float>(QuietNaNBits)) == 0);
    CHECK(plume_tick::FloorToIntSaturate(1.0e20f) == NumericLimits<int32>::Max());
    CHECK(plume_tick::FloorToIntSaturate(-1.0e20f) == NumericLimits<int32>::Min());
    CHECK(plume_tick::FloorToIntSaturate(-Half) == -1);
    CHECK(plume_tick::FloorToIntSaturate(3.5f) == 3);
}

// 고정 틱(8.20.2절): dt = 3.5F → step 3(남은 0.5F), 다음 dt = 0.5F → Fmod 이어 받아 step 1, dt < F
// → step 0(나이·tick 수·step 값 그대로). 누적은 ResetAll 뒤에도 남는다.
TEST(Plume_FixedTickBudget) {
    PlumeCompiledSystemData data;
    MakeSystem(data, TimeOptions());
    HandSettings hand(data);
    hand.settings.fixedTick = Fixed;
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    TickBy(*batch, ThreeAndHalfFixed);
    CHECK(batch->TickCount() == 3u);
    CHECK(instance->TickCount() == 3);
    CHECK(instance->Age() == 3.0f * Fixed);
    CHECK(StepIs(*instance, 2, 3, 1.0f, Fixed, ThreeAndHalfFixed));

    TickBy(*batch, Eighth);
    CHECK(batch->TickCount() == 4u);
    CHECK(instance->Age() == 4.0f * Fixed);
    CHECK(StepIs(*instance, 0, 1, 1.0f, Fixed, Eighth));

    TickBy(*batch, Sixteenth);
    CHECK(batch->TickCount() == 4u);
    CHECK(instance->TickCount() == 4);
    CHECK(instance->Age() == 4.0f * Fixed);
    CHECK(StepIs(*instance, 0, 1, 1.0f, Fixed, Eighth));

    // 누적 1.0625: Fmod 0.0625 + 0.1875 = F → step 1(지웠다면 0.1875 < F라 step 0).
    REQUIRE(static_cast<bool>(instance->Activate(PlumeResetMode::ResetAll)));
    TickBy(*batch, ThreeSixteenths);
    CHECK(instance->TickCount() == 1);
    CHECK(instance->Age() == Fixed);
}

// substep 상한(maxTickSubsteps)과 F ≤ 0(아무것도 하지 않음), 아주 작은 F(기본 상한 100).
TEST(Plume_FixedTickLimits) {
    PlumeCompiledSystemData data;
    MakeSystem(data, TimeOptions());
    HandSettings hand(data);
    hand.settings.fixedTick = Fixed;
    UniquePtr<PlumeSystemBatch> capped = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*capped, stream, 0);
    PlumeBatchTickArgs args = TimeArgs(ThreeAndHalfFixed);
    args.maxTickSubsteps = SubstepCap;
    TickArgs(*capped, args);
    CHECK(instance->TickCount() == SubstepCap);
    CHECK(StepIs(*instance, 1, SubstepCap, 1.0f, Fixed, ThreeAndHalfFixed));

    hand.settings.fixedTick = 0.0f;
    UniquePtr<PlumeSystemBatch> zero = MakeBatch(hand.settings);
    PlumeSystemInstance* idle = Add(*zero, stream, 0);
    TickBy(*zero, ThreeAndHalfFixed);
    CHECK(zero->TickCount() == 0u);
    CHECK(idle->State() == PlumeSystemInstanceState::PendingSpawn);
    CHECK(idle->Age() == 0.0f);

    hand.settings.fixedTick = TinyFixed;
    UniquePtr<PlumeSystemBatch> tiny = MakeBatch(hand.settings);
    PlumeSystemInstance* busy = Add(*tiny, stream, 0);
    TickBy(*tiny, FrameDelta);
    CHECK(tiny->TickCount() == static_cast<uint32>(DefaultSubstepCap));
    CHECK(busy->TickCount() == DefaultSubstepCap);
}

// 최대 dt(8.20.2절): dt 0.5 → 시스템 dt 0.125(나이 += 0.125), 비율 = 0.125 / 0.5, 엔진 dt 0.5.
// limitDeltaTime 거짓이면 그대로다. 실행 때 Disabled된 이미터만 있어도 clamp한다(컴파일 결과의
// enabled 이미터로 정한다).
TEST(Plume_MaxDeltaTimeClamp) {
    PlumeCompiledSystemData data;
    MakeSystem(data, TimeOptions());
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* clamped = Add(*batch, stream, 0);
    TickBy(*batch, Half);
    CHECK(clamped->Age() == Eighth);
    CHECK(StepIs(*clamped, 0, 1, Eighth / Half, Eighth, Half));

    UniquePtr<PlumeSystemBatch> unlimited = MakeBatch(hand.settings);
    PlumeSystemInstance* unclamped = Add(*unlimited, stream, 0);
    PlumeBatchTickArgs args = TimeArgs(Half);
    args.limitDeltaTime = false;
    TickArgs(*unlimited, args);
    CHECK(unclamped->Age() == Half);
    CHECK(StepIs(*unclamped, 0, 1, 1.0f, Half, Half));

    UniquePtr<PlumeSystemBatch> disabled = MakeBatch(hand.settings);
    PlumeSystemInstance* quiet = Add(*disabled, stream, 0);
    REQUIRE(static_cast<bool>(quiet->Users().SetInt(
        "User.EmitterState", static_cast<int32>(PlumeExecutionState::Disabled))));
    TickBy(*disabled, Half);
    CHECK(quiet->Age() == Eighth);
}

// dt 0: clamp가 비율을 0 / 0 = NaN으로 덮어쓴다(UE와 같다 — PUD148). 건너뛰기: dt ≤ 값이면 나이·
// tick 수·위치 그대로다.
TEST(Plume_TickSkipAndZeroDelta) {
    PlumeCompiledSystemData data;
    MakeSystem(data, TimeOptions());
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    TickBy(*batch, 0.0f);
    CHECK(instance->TickCount() == 1);
    CHECK(math::IsNaN(instance->Frame().systemTimeStepFraction));

    UniquePtr<PlumeSystemBatch> skipping = MakeBatch(hand.settings);
    PlumeSystemInstance* skipped = Add(*skipping, stream, 0);
    PlumeBatchTickArgs args = TimeArgs(Eighth);
    args.skipTickDeltaTime = Eighth;
    TickArgs(*skipping, args);
    CHECK(skipping->TickCount() == 0u);
    CHECK(skipped->State() == PlumeSystemInstanceState::PendingSpawn);
    CHECK(skipped->Age() == 0.0f);
    args.deltaTime = Fixed;
    args.worldDeltaTime = Fixed;
    TickArgs(*skipping, args);
    CHECK(skipped->State() == PlumeSystemInstanceState::Running);
    CHECK(skipped->Age() == Eighth);
}

// 완료 알림은 step마다 난다(UE substep 동기 finalize): 첫 step에서 끝난 인스턴스의 처리기는 묶음
// tick 수 1을 본다. 남은 step은 빈 묶음이라 돌지 않는다(UE Tick_GameThread_Internal 앞부분).
TEST(Plume_FixedTickNotifiesPerStep) {
    PlumeCompiledSystemData data;
    MakeSystem(data, TimeOptions());
    HandSettings hand(data);
    hand.settings.fixedTick = Fixed;
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    uint32 seenTicks = 0;
    int32 calls = 0;
    PlumeSystemBatch* observed = batch.Get();
    instance->SetCompletionHandler(PlumeCompletionHandler::CreateLambda(
        [&seenTicks, &calls, observed](PlumeSystemInstance&, bool) noexcept {
            seenTicks = observed->TickCount();
            ++calls;
        }));
    REQUIRE(static_cast<bool>(
        instance->Users().SetInt("User.State", static_cast<int32>(PlumeExecutionState::Complete))));
    TickBy(*batch, ThreeAndHalfFixed);
    CHECK(calls == 1);
    CHECK(seenTicks == 1u);
    CHECK(batch->TickCount() == 1u);
}

// 잘못된 인자: 최대 dt 0 이하·무한, substep 음수, 건너뛰기 음수·NaN은 Tick InvalidArgument이고
// 시스템 설정 fixedTick NaN·warmup 수 음수·간격 무한은 Create InvalidArgument다.
TEST(Plume_TickTimeRejectsBadValues) {
    PlumeCompiledSystemData data;
    MakeSystem(data, TimeOptions());
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    const float nanFloat = platform::BitCast<float>(QuietNaNBits);
    const float infinityFloat = platform::BitCast<float>(InfinityBits);
    struct BadArgs {
        float maxDelta;
        int32 substeps;
        float skip;
    };

    const BadArgs cases[] = {{0.0f, 1, 0.0f},    {-1.0f, 1, 0.0f},   {infinityFloat, 1, 0.0f},
                             {Eighth, -1, 0.0f}, {Eighth, 1, -1.0f}, {Eighth, 1, nanFloat}};
    for (const BadArgs& item : cases) {
        PlumeBatchTickArgs args = TimeArgs(FrameDelta);
        args.maxDeltaTimePerTick = item.maxDelta;
        args.maxTickSubsteps = item.substeps;
        args.skipTickDeltaTime = item.skip;
        CHECK(!PlumeBatchTickArgsValid(args));
        CHECK(batch->Tick(args).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(batch->TickCount() == 0u);
    HandSettings bad(data);
    bad.settings.fixedTick = nanFloat;
    CHECK(PlumeSystemBatch::Create(bad.settings).Error() == ErrorCode::InvalidArgument);
    HandSettings negative(data);
    negative.settings.warmupTickCount = -1;
    CHECK(PlumeSystemBatch::Create(negative.settings).Error() == ErrorCode::InvalidArgument);
    HandSettings infinite(data);
    infinite.settings.warmupTickDelta = infinityFloat;
    CHECK(PlumeSystemBatch::Create(infinite.settings).Error() == ErrorCode::InvalidArgument);
}

} // namespace plume_tick_time_tests_file
