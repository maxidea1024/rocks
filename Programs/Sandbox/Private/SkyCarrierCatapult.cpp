#include "SkyCarrierCatapult.h"

#include "SkyCarrierLayout.h"
#include "SkyCarrierTour.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>

namespace sandbox {

namespace {

// 한 바퀴의 주기 수와, 그중 하나가 사출하는 투어 시각(초)이다. 갑판 근접 장면(75.2–82초) 안이다.
constexpr double CyclesPerLap = 4.0;
constexpr double TourLaunchSeconds = 79.5;

// 사출 레일이다(SkyCarrierParkedFighters의 번호). 이 자리에는 세워 둔 기체를 두지 않는다.
constexpr const SkyCarrierSpot& Rail = SkyCarrierParkedFighters[SkyCarrierCatapultFighter];

// 착함: 우현 뒤에서 날아와 세워 둔 기체들 위로 옆걸음해 레일에 내려앉는다. 레일 기준 m이고 조절점
// 사이는 SkyCarrierKnotSeconds다. 마지막 셋이 같아 멈춘 채로 끝난다.
constexpr SkyCarrierKnot LandingPath[] = {
    {-1506.0, 249.0, 120.0}, {-1186.0, 189.0, 110.0}, {-896.0, 139.0, 95.0}, {-646.0, 99.0, 80.0},
    {-446.0, 71.0, 66.0},    {-296.0, 53.0, 54.0},    {-186.0, 41.0, 43.0},  {-111.0, 34.0, 34.0},
    {-61.0, 30.0, 27.0},     {-30.0, 27.0, 21.0},     {-12.0, 22.0, 17.0},   {-3.0, 15.0, 14.5},
    {0.0, 7.0, 12.0},        {0.0, 1.2, 8.0},         {0.0, 0.0, 4.2},       {0.0, 0.0, 1.2},
    {0.0, 0.0, 0.0},         {0.0, 0.0, 0.0},         {0.0, 0.0, 0.0}};
constexpr double LandingSeconds =
    (sizeof(LandingPath) / sizeof(LandingPath[0]) - 3) * SkyCarrierKnotSeconds;
// 바퀴가 레일에 닿는 주기 시각이다: 유도원이 머리 위로 X를 그린다.
constexpr double TouchdownSeconds = 19.7;
// 착함 경로에서 바퀴를 내리는 시각이다. 배에서 300 m쯤 떨어져 바뀌는 것이 보이지 않는다.
constexpr double WheelsDownSeconds = 8.0;

// 사출: 레일 위에서 밀리는 시간(초)과 가속(cm/s²), 그 뒤의 가속이다.
constexpr double StrokeSeconds = 2.2;
constexpr double StrokeAcceleration = 3400.0;
constexpr double FreeAcceleration = 1400.0;
// 갑판을 벗어난 뒤 솟는 가속(cm/s²)과 우현으로 벌어지는 크기(cm/s³), 그때의 기울기(도)다.
constexpr double ClimbAcceleration = 600.0;
constexpr double DriftJerk = 210.0;
constexpr double DriftRollDegrees = 24.0;
constexpr double DriftRollSeconds = 3.0;
constexpr double WheelsUpSeconds = 2.6;
constexpr double GoneSeconds = 9.5;

// 신호에 맞춘 추력이다: 발진 장교가 출력을 올리는 동안(초) 커지고, 경례 뒤에 애프터버너를 켠다.
constexpr double PowerUpStart = 30.6;
constexpr double PowerUpEnd = 35.4;
constexpr double BurnerStart = 36.8;
constexpr double BurnerEnd = 38.6;
constexpr double IdleThrottle = 0.12;
constexpr double HoverThrottle = 0.75;

// 느릴수록 기수가 함수를 본다(떠 있을 때는 진행 방향이 뜻이 없다).
constexpr double SlowSpeed = 7000.0;
constexpr double FlareDegrees = 9.0;
constexpr double MaxRollDegrees = 32.0;

SkyCarrierPose Landing(double seconds) noexcept {
    const SkyCarrierSample sample = SkyCarrierAlong(LandingPath, seconds);
    const double slow = rocks::math::Max(0.0, 1.0 - sample.velocity.Length() / SlowSpeed);
    rocks::Rotator<double> rotation = rocks::Rotator<double>::FromDirection(
        sample.velocity * (1.0 - slow) + rocks::Vec3d(5000.0 * slow, 0.0, 0.0));
    const double yaw = rocks::math::DegreesToRadians(rotation.yaw);
    const rocks::Vec3d& a = sample.acceleration;
    const double lateral = a.y * rocks::math::Cos(yaw) - a.x * rocks::math::Sin(yaw);
    // 줄이는 만큼 기수를 들고, 옆으로 가속하는 만큼 기운다.
    rotation.pitch += rocks::math::Clamp(
        rocks::math::RadiansToDegrees(rocks::math::Atan2(-a.x, 2.0 * SkyCarrierGravity)), 0.0,
        FlareDegrees);
    rotation.roll = rocks::math::Clamp(
        rocks::math::RadiansToDegrees(rocks::math::Atan2(lateral, SkyCarrierGravity)),
        -MaxRollDegrees, MaxRollDegrees);
    return {sample.location, rotation.ToQuaternion()};
}

SkyCarrierPose Launching(double seconds) noexcept {
    const double stroke = rocks::math::Min(seconds, StrokeSeconds);
    const double free = rocks::math::Max(seconds - StrokeSeconds, 0.0);
    const double speed = StrokeAcceleration * StrokeSeconds;
    const rocks::Vec3d location(0.5 * StrokeAcceleration * stroke * stroke + speed * free +
                                    0.5 * FreeAcceleration * free * free,
                                DriftJerk * free * free * free / 6.0,
                                0.5 * ClimbAcceleration * free * free);
    const rocks::Vec3d velocity(StrokeAcceleration * stroke + FreeAcceleration * free + 1.0,
                                0.5 * DriftJerk * free * free, ClimbAcceleration * free);
    rocks::Rotator<double> rotation = rocks::Rotator<double>::FromDirection(velocity);
    rotation.roll = DriftRollDegrees * rocks::math::SmoothStep(0.0, DriftRollSeconds, free);
    return {location, rotation.ToQuaternion()};
}

} // namespace

double SkyCarrierDeckSecondsAt(double lapSeconds) noexcept {
    const double cycle = SkyCarrierTourLapSeconds() / CyclesPerLap;
    // 두 주기를 더해 음수가 되지 않게 한다.
    return rocks::math::Fmod(rocks::math::Max(lapSeconds, 0.0) - TourLaunchSeconds +
                                 SkyCarrierCatapultSeconds + 2.0 * cycle,
                             cycle);
}

bool SkyCarrierCatapultAt(double deckSeconds, SkyCarrierCatapultState& state) noexcept {
    const double cycle = SkyCarrierTourLapSeconds() / CyclesPerLap;
    const double launched = deckSeconds - SkyCarrierCatapultSeconds;
    // 착함은 앞 주기의 끝에서 시작한다.
    const double landing =
        (launched > 0.0 ? deckSeconds - cycle : deckSeconds) - TouchdownSeconds + LandingSeconds;
    SkyCarrierPose local{rocks::Vec3d(), rocks::Quatd::Identity()};
    state.controls = SkyCarrierControls{};
    state.wheels = true;
    if (launched > 0.0 && launched <= GoneSeconds) {
        local = Launching(launched);
        state.wheels = launched < WheelsUpSeconds;
        state.controls.throttle = 1.0f;
        state.controls.burner = 1.0f;
    } else if (landing < 0.0) {
        return false;
    } else if (landing < LandingSeconds) {
        local = Landing(landing);
        state.wheels = landing > WheelsDownSeconds;
        state.controls.throttle = static_cast<float>(HoverThrottle);
    } else {
        const double settle =
            rocks::math::SmoothStep(TouchdownSeconds, TouchdownSeconds + 1.5, deckSeconds);
        const double power = rocks::math::SmoothStep(PowerUpStart, PowerUpEnd, deckSeconds);
        state.controls.throttle = static_cast<float>(
            rocks::math::Lerp(rocks::math::Lerp(HoverThrottle, IdleThrottle, settle), 1.0, power));
        state.controls.burner =
            static_cast<float>(rocks::math::SmoothStep(BurnerStart, BurnerEnd, deckSeconds));
    }

    // 레일에 선 자세(앞바퀴가 레일에 올라 기수가 조금 들린다)를 바탕으로 움직인다.
    const rocks::Quatd rail = rocks::Rotator<double>(Rail.pitch, Rail.yaw, 0.0).ToQuaternion();
    state.pose.location = rocks::Vec3d(Rail.x, Rail.y, Rail.z) + local.location;
    state.pose.rotation = local.rotation * rail;
    return true;
}

} // namespace sandbox
