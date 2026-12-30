#include "SkyCarrierCourse.h"

#include "SkyCarrierSpline.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Platform/PlatformMath.h>

namespace sandbox {

namespace {

// 코스의 조절점(항모 원점 기준 m)이다. 항모 위아래 여유와 9.9 g 이하를 확인한 값이다.
constexpr SkyCarrierKnot CoursePath[] = {
    {3117.0, -3177.0, -655.0}, {2767.0, -2820.0, -650.0}, {2406.3, -2473.5, -690.0},
    {2038.5, -2134.0, -722.0}, {1750.7, -1729.8, -712.0}, {1352.5, -1434.3, -622.0},
    {1057.7, -1037.2, -475.0}, {691.5, -710.1, -325.0},   {354.7, -368.0, -200.0},
    {16.0, -14.0, -105.0},     {-327.0, 335.9, -30.0},    {-677.0, 692.9, 110.0},
    {-956.9, 992.6, 370.0},    {-1043.9, 1131.4, 760.0},  {-879.2, 984.8, 1080.0},
    {-641.6, 699.6, 1090.0},   {-467.0, 478.7, 790.0},    {-278.0, 285.9, 430.0},
    {-96.0, 100.3, 130.0},     {148.9, -163.8, 42.0},     {449.2, -541.5, 45.0},
    {763.0, -975.9, 165.0},    {1020.8, -1367.4, 370.0},  {1271.8, -1723.4, 600.0}};

// 링 하나의 자리다: 곡의 마디(0.5는 셋째 박), 안쪽 반지름(m), 화음의 으뜸음과 가락의 음(레에서 잰
// 반음 — 화음은 곡을 따라 레, 시 플랫, 라를 돈다), PERFECT 판정이다.
struct Gate {
    double bar;
    double radius;
    float chord;
    float melody;
    bool perfect;
};

// 다섯 마디 묶음이다. 갈수록 촘촘해지고 가락이 높아진다. 열한째가 항모 배 밑, 마지막이 급강하 중에
// 항모를 테로 두르는 링이다.
constexpr Gate Gates[SkyCarrierCourseRings] = {
    {114.0, 24.0, 0.0f, 0.0f, true},    {115.0, 24.0, -4.0f, 3.0f, true},
    {116.0, 24.0, -5.0f, 7.0f, true},   {117.0, 24.0, -4.0f, 8.0f, true},

    {118.0, 24.0, 0.0f, 12.0f, true},   {119.0, 24.0, -4.0f, 8.0f, true},
    {120.0, 24.0, -5.0f, 7.0f, true},   {121.0, 24.0, -4.0f, 3.0f, true},
    {121.5, 24.0, -4.0f, 5.0f, false},

    {122.0, 24.0, 0.0f, 0.0f, true},    {123.0, 21.0, -4.0f, 3.0f, true},
    {123.5, 21.0, -4.0f, 8.0f, true},   {124.0, 24.0, -5.0f, 11.0f, true},
    {125.0, 24.0, -4.0f, 12.0f, true},  {125.5, 24.0, -4.0f, 15.0f, true},

    {126.0, 26.0, 0.0f, 12.0f, true},   {127.0, 26.0, -4.0f, 15.0f, true},
    {127.5, 26.0, -4.0f, 20.0f, false}, {128.0, 26.0, -5.0f, 19.0f, true},
    {129.0, 26.0, -4.0f, 15.0f, true},  {129.5, 26.0, -4.0f, 17.0f, true},

    {130.0, 26.0, 0.0f, 12.0f, true},   {130.5, 26.0, 0.0f, 15.0f, true},
    {131.0, 26.0, -5.0f, 19.0f, true},  {131.5, 26.0, -5.0f, 16.0f, true},
    {132.0, 26.0, 0.0f, 19.0f, true},   {132.5, 26.0, 0.0f, 17.0f, true},
    {133.0, 28.0, 0.0f, 24.0f, true}};

constexpr double BeatsPerBar = 4.0;
// 박이 잦아드는 빠르기다(한 박에 e의 -5제곱).
constexpr double PulseDecay = 5.0;
// 링의 점수와, 앞서 이어서 지난 링마다 더하는 점수다.
constexpr rocks::uint32 PerfectPoints = 500;
constexpr rocks::uint32 GreatPoints = 300;
constexpr rocks::uint32 ComboPoints = 10;

constexpr double SecondsOf(const Gate& gate) noexcept {
    return gate.bar * BeatsPerBar * SkyCarrierBeatSeconds - SkyCarrierCourseMusicStart;
}

static_assert(SecondsOf(Gates[0]) > 0.0 &&
              SecondsOf(Gates[SkyCarrierCourseRings - 1]) < SkyCarrierCourseSeconds);

// 기체가 옆으로 한 바퀴 구르는 구간이다. +는 오른쪽이다.
struct BarrelRoll {
    double start;
    double length;
    double turns;
};

constexpr BarrelRoll Rolls[] = {{13.0, 4.0, 1.0}};

// 도약이다. 이 시간(초) 동안 이만큼(cm) 처졌다가, 점화하면 경로를 벗어나 이 가속(cm/s²)으로 곧장
// 나아간다. 가속은 수평에서 이만큼(기울기) 위를 향해 기수가 하늘로 들린다.
constexpr double GatherSeconds = 0.9;
constexpr double GatherBack = 700.0;
constexpr double BoostAcceleration = 26000.0;
constexpr double BoostClimb = 0.26;
constexpr double BurnerRise = 0.06;
// 도약하면 이 시간(초)에 걸쳐 날개를 수평으로 편다.
constexpr double LevelSeconds = 1.0;
constexpr double BurnerSurge = 0.5;
constexpr double BurnerSettle = 0.22;

// 기울기는 이 시간(초) 앞뒤의 가속을 섞어 정한다: 가속이 뒤집히는 자리에서 튀지 않는다.
constexpr double BankSpread = 1.2;
// 구름 사이를 누비는 동안은 중력을 이 배로 셈해 덜 기울고, 카메라는 더 덜 기운다. 솟아오르기
// 전(초)에 1배로 돌아온다.
constexpr double WeaveWeight = 3.0;
constexpr double CameraWeaveWeight = 6.0;
constexpr double WeaveEnd = 13.0;
constexpr double ClimbStart = 18.0;
// 급강하에서 빠져나오면 느끼는 무게가 반대로 뒤집힌다. 이 구간(초)에는 옆(수평 단위 방향)으로
// 기대는 가속(cm/s²)을 더해 반 바퀴를 완만하게 돈다.
constexpr double LeanStart = 27.0;
constexpr double LeanEnd = 33.0;
constexpr double LeanAcceleration = 4000.0;
constexpr double LeanX = -0.714;
constexpr double LeanY = -0.700;

// 경쟁기는 이만큼(초) 앞서 날고 링 안에서 이 거리(cm)로 빙글 돈다.
constexpr double RivalLead = 0.85;
constexpr double RivalOffset = 1100.0;
constexpr double RivalTurnSeconds = 5.3;

// 쫓는 카메라의 거리(cm)와 늦게 따라오는 시간(초)이다. 급선회에서 기체가 화면 안쪽으로 미끄러진다.
constexpr double ChaseBack = 2700.0;
constexpr double ChaseUp = 620.0;
constexpr double ChaseLag = 0.16;
constexpr double ChaseLookAhead = 6000.0;
constexpr double ChaseFieldOfView = 78.0;
// 링을 지날 때 시야가 잠깐 넓어진다(도, 초).
constexpr double RushFieldOfView = 6.0;
constexpr double RushSeconds = 0.30;
// 도약하면 카메라가 멈춰 선다(멎는 데 걸리는 시간 — 초).
constexpr double FarewellSettle = 0.8;
// 힘을 모을 때 좁아지고, 점화하면 벌어졌다가, 멀어지는 기체를 따라 다시 좁아지는 시야(도)다.
constexpr double GatherFieldOfView = -6.0;
constexpr double KickFieldOfView = 20.0;
constexpr double KickSeconds = 0.45;
constexpr double FarewellFieldOfView = -26.0;
// 점화의 충격에 카메라가 떨린다: 크기(도), 잦아드는 시간(초), 흔들림의 빠르기(rad/s)다.
constexpr double ShakeDegrees = 0.9;
constexpr double ShakeSettle = 0.32;
constexpr double ShakePitchRate = 71.0;
constexpr double ShakeYawRate = 53.0;
constexpr double ShakeRollRate = 43.0;

constexpr double Tau = 6.283185307179586;

// 구르기를 뺀 기체의 축이다. 위쪽은 느끼는 무게의 반대다(가속 + 중력을 버티는 힘).
struct Frame {
    rocks::Vec3d location;
    rocks::Vec3d forward;
    rocks::Vec3d up;
};

// 0번 기체의 비행이다: 코스를 돌다 도약하면 곧장 가속한다. 위치와 속도가 이어진다.
SkyCarrierSample Fly(double seconds) noexcept {
    SkyCarrierSample sample =
        SkyCarrierAlong(CoursePath, rocks::math::Min(seconds, SkyCarrierBoostSeconds));
    const rocks::Vec3d ahead = SkyCarrierDirection(sample.velocity);
    sample.location =
        sample.location -
        ahead * (GatherBack * rocks::math::SmoothStep(SkyCarrierBoostSeconds - GatherSeconds,
                                                      SkyCarrierBoostSeconds, seconds));
    const double past = seconds - SkyCarrierBoostSeconds;
    if (past <= 0.0) {
        return sample;
    }

    const rocks::Vec3d level = SkyCarrierDirection(rocks::Vec3d(ahead.x, ahead.y, 0.0));
    sample.acceleration =
        SkyCarrierDirection(level + rocks::Vec3d(0.0, 0.0, BoostClimb)) * BoostAcceleration;
    sample.location =
        sample.location + sample.velocity * past + sample.acceleration * (0.5 * past * past);
    sample.velocity = sample.velocity + sample.acceleration * past;
    return sample;
}

SkyCarrierSample Cruise(double seconds) noexcept {
    return SkyCarrierAlong(CoursePath, seconds);
}

enum class Flight : rocks::uint8 {
    Leap,
    Cruise,
};

// 기울기를 정하는 무게다: 가속, weave배로 센 중력, 급강하 끝에서 옆으로 기대는 힘이다.
rocks::Vec3d LoadAt(double seconds, double weave) noexcept {
    const double weight =
        weave + (1.0 - weave) * rocks::math::SmoothStep(WeaveEnd, ClimbStart, seconds);
    const double turn = rocks::math::Clamp((seconds - LeanStart) / (LeanEnd - LeanStart), 0.0, 1.0);
    const double push = rocks::math::Sin(0.5 * Tau * turn);
    return Cruise(seconds).acceleration + rocks::Vec3d(0.0, 0.0, weight * SkyCarrierGravity) +
           rocks::Vec3d(LeanX, LeanY, 0.0) * (LeanAcceleration * push * push);
}

// 기울기는 언제나 코스의 가속으로 정한다. 점화에서 뛰는 가속을 섞으면 표본이 그 순간을 지날 때마다
// 기체가 덜컥거린다.
Frame FrameAt(double seconds, Flight flight = Flight::Leap, double weave = WeaveWeight) noexcept {
    const SkyCarrierSample sample = flight == Flight::Leap ? Fly(seconds) : Cruise(seconds);
    Frame frame;
    frame.location = sample.location;
    frame.forward = SkyCarrierDirection(sample.velocity);
    rocks::Vec3d load;
    for (rocks::int32 step = -SkyCarrierBankSamples; step <= SkyCarrierBankSamples; ++step) {
        const double at = seconds + BankSpread * step / SkyCarrierBankSamples;
        load = load + LoadAt(at, weave) * SkyCarrierBankWeight(step);
    }

    if (flight == Flight::Leap) {
        const double level = rocks::math::SmoothStep(
            SkyCarrierBoostSeconds, SkyCarrierBoostSeconds + LevelSeconds, seconds);
        load = SkyCarrierDirection(load) * (1.0 - level) + rocks::Vec3d(0.0, 0.0, level);
    }

    frame.up = SkyCarrierDirection(load - frame.forward * rocks::Dot(load, frame.forward));
    return frame;
}

double RollAt(double seconds) noexcept {
    double turns = 0.0;
    for (const BarrelRoll& roll : Rolls) {
        turns +=
            roll.turns * rocks::math::SmoothStep(roll.start, roll.start + roll.length, seconds);
    }

    return turns * 360.0;
}

} // namespace

SkyCarrierRing SkyCarrierRingAt(const rocks::Vec3d& origin, rocks::uint32 index) noexcept {
    const Gate& gate = Gates[index];
    const Frame frame = FrameAt(SecondsOf(gate));
    SkyCarrierRing ring;
    ring.pose.location = origin + frame.location;
    ring.pose.rotation = SkyCarrierFacing(frame.forward, frame.up);
    ring.radius = gate.radius;
    ring.seconds = SecondsOf(gate);
    ring.chord = gate.chord;
    ring.melody = gate.melody;
    ring.perfect = gate.perfect;
    return ring;
}

rocks::uint32 SkyCarrierRingsPassed(double seconds) noexcept {
    rocks::uint32 count = 0;
    while (count < SkyCarrierCourseRings && SecondsOf(Gates[count]) <= seconds) {
        ++count;
    }

    return count;
}

rocks::uint32 SkyCarrierRingPoints(rocks::uint32 index) noexcept {
    return (Gates[index].perfect ? PerfectPoints : GreatPoints) + ComboPoints * index;
}

double SkyCarrierBeatPulse(double seconds) noexcept {
    const double beat =
        rocks::math::Max(seconds + SkyCarrierCourseMusicStart, 0.0) / SkyCarrierBeatSeconds;
    return rocks::platform::PlatformMath::Exp(-PulseDecay * rocks::math::Fmod(beat, 1.0));
}

double SkyCarrierSinceRing(double seconds) noexcept {
    const rocks::uint32 passed = SkyCarrierRingsPassed(seconds);
    return passed == 0 ? -1.0 : seconds - SecondsOf(Gates[passed - 1]);
}

SkyCarrierPose SkyCarrierCoursePoseAt(const rocks::Vec3d& origin, rocks::uint32 index,
                                      double seconds) noexcept {
    const double at = index == 0 ? seconds : seconds + RivalLead;
    // 경쟁기는 도약하지 않아 뒤처진다.
    const Frame frame = FrameAt(at, index == 0 ? Flight::Leap : Flight::Cruise);
    SkyCarrierPose pose;
    pose.location = origin + frame.location;
    pose.rotation = SkyCarrierFacing(frame.forward, frame.up);
    if (index == 0) {
        pose.rotation =
            pose.rotation * rocks::Rotator<double>(0.0, 0.0, RollAt(seconds)).ToQuaternion();
        return pose;
    }

    const double angle = Tau * at / RivalTurnSeconds;
    pose.location = pose.location + pose.rotation.RotateVector(
                                        rocks::Vec3d(0.0, RivalOffset * rocks::math::Cos(angle),
                                                     RivalOffset * rocks::math::Sin(angle)));
    return pose;
}

double SkyCarrierCourseSpeedAt(double seconds) noexcept {
    return Fly(seconds).velocity.Length();
}

double SkyCarrierGatherAt(double seconds) noexcept {
    return seconds >= SkyCarrierBoostSeconds
               ? 0.0
               : rocks::math::SmoothStep(SkyCarrierBoostSeconds - GatherSeconds,
                                         SkyCarrierBoostSeconds - 0.4 * GatherSeconds, seconds);
}

double SkyCarrierBurnerAt(double seconds) noexcept {
    const double past = seconds - SkyCarrierBoostSeconds;
    if (past <= 0.0) {
        return 0.0;
    }

    return rocks::math::SmoothStep(0.0, BurnerRise, past) *
           (1.0 + BurnerSurge * rocks::platform::PlatformMath::Exp(-past / BurnerSettle));
}

ShowcaseTourPose SkyCarrierCourseCameraAt(const rocks::Vec3d& origin, double seconds) noexcept {
    // 배웅: 카메라의 시각만 느려지다 멎는다(속도가 끊기지 않는다).
    const double past = rocks::math::Max(seconds - SkyCarrierBoostSeconds, 0.0);
    const double held =
        seconds - past +
        FarewellSettle * (1.0 - rocks::platform::PlatformMath::Exp(-past / FarewellSettle));
    // 카메라는 처지거나 튀어나가지 않는 경로를 따른다: 기체가 다가왔다가 멀어진다.
    const Frame follow = FrameAt(held - ChaseLag, Flight::Cruise, CameraWeaveWeight);
    const Frame pilot = FrameAt(seconds);
    const rocks::Vec3d eye =
        FrameAt(held, Flight::Cruise).location - follow.forward * ChaseBack + follow.up * ChaseUp;
    // 멈춰 선 카메라는 기체를 보고, 쫓는 동안은 기체 앞을 본다.
    const double farewell = rocks::math::SmoothStep(0.0, 1.5, past);
    const rocks::Vec3d target =
        pilot.location + pilot.forward * (ChaseLookAhead * (1.0 - farewell));
    const rocks::Vec3d up =
        SkyCarrierDirection(follow.up * (1.0 - farewell) + rocks::Vec3d(0.0, 0.0, 1.0) * farewell);
    ShowcaseTourPose camera;
    camera.location = origin + eye;
    // 단위 회전이라 실패하지 않는다.
    const auto rotation = rocks::Rotator<double>::TryFromQuaternion(
        SkyCarrierFacing(SkyCarrierDirection(target - eye), up));
    if (rotation) {
        camera.rotation = rotation.Value();
    }

    const double shake =
        past > 0.0 ? ShakeDegrees * rocks::platform::PlatformMath::Exp(-past / ShakeSettle) : 0.0;
    camera.rotation.pitch += shake * rocks::math::Sin(past * ShakePitchRate);
    camera.rotation.yaw += shake * rocks::math::Sin(past * ShakeYawRate);
    camera.rotation.roll += 0.8 * shake * rocks::math::Sin(past * ShakeRollRate);

    double rush = 0.0;
    for (const Gate& gate : Gates) {
        // 촘촘한 링에서도 더 벌어지지 않게 가장 가까운 링만 센다.
        const double since = (seconds - SecondsOf(gate)) / RushSeconds;
        rush = rocks::math::Max(rush, rocks::platform::PlatformMath::Exp(-since * since));
    }

    // 시야는 점화하는 0.06초 동안 벌어진다.
    const double gathered = rocks::math::SmoothStep(SkyCarrierBoostSeconds - GatherSeconds,
                                                    SkyCarrierBoostSeconds, seconds) *
                            (1.0 - rocks::math::SmoothStep(0.0, BurnerRise, past));
    const double kick = rocks::math::SmoothStep(0.0, BurnerRise, past) *
                        rocks::platform::PlatformMath::Exp(-past / KickSeconds);
    camera.fieldOfView = ChaseFieldOfView + RushFieldOfView * rush * (1.0 - farewell) +
                         GatherFieldOfView * gathered + KickFieldOfView * kick +
                         FarewellFieldOfView * rocks::math::SmoothStep(0.3, 2.2, past);
    return camera;
}

} // namespace sandbox
