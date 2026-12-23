#include "SkyCarrierCourse.h"

#include "SkyCarrierSpline.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>

namespace sandbox {

namespace {

// 코스의 조절점(항모 원점 기준 m)이다. 항모 위아래 여유와 9.9 g 이하를 확인한 값이다.
constexpr SkyCarrierKnot CoursePath[] = {
    {3117.0, -3177.0, -655.0}, {2767.0, -2820.0, -650.0}, {2395.6, -2484.0, -690.0},
    {2009.9, -2162.0, -722.0}, {1777.5, -1703.6, -712.0}, {1323.9, -1462.3, -622.0},
    {1077.3, -1017.9, -475.0}, {687.9, -713.6, -325.0},   {350.4, -372.2, -200.0},
    {16.0, -14.0, -105.0},     {-327.0, 335.9, -30.0},    {-677.0, 692.9, 110.0},
    {-956.9, 992.6, 370.0},    {-1043.9, 1131.4, 760.0},  {-879.2, 984.8, 1080.0},
    {-641.6, 699.6, 1090.0},   {-467.0, 478.7, 790.0},    {-278.0, 285.9, 430.0},
    {-96.0, 100.3, 130.0},     {148.9, -163.8, 42.0},     {449.2, -541.5, 45.0},
    {763.0, -975.9, 165.0},    {1020.8, -1367.4, 370.0},  {1271.8, -1723.4, 600.0}};

struct Gate {
    double seconds;
    double radius;
};

// 링을 지나는 시각과 안쪽 반지름(m)이다. 일곱째가 항모 배 밑, 마지막이 급강하 중에 항모를 테로
// 두르는 링이다.
constexpr Gate Gates[SkyCarrierCourseRings] = {
    {2.4, 24.0},  {4.2, 24.0},  {6.1, 24.0},  {8.1, 24.0},  {10.1, 24.0},
    {12.9, 24.0}, {15.9, 21.0}, {19.8, 26.0}, {23.0, 26.0}, {30.6, 28.0}};

// 기체가 옆으로 한 바퀴 구르는 구간이다. +는 오른쪽이다.
struct BarrelRoll {
    double start;
    double length;
    double turns;
};

constexpr BarrelRoll Rolls[] = {{13.5, 1.5, 1.0}, {36.9, 1.7, -2.0}};

// 기울기는 이 시간(초) 앞뒤의 가속을 고루 섞어 정한다: 가속이 뒤집히는 자리에서 튀지 않는다.
constexpr double BankSpread = 0.7;
constexpr rocks::int32 BankSamples = 4;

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
constexpr double RushFieldOfView = 9.0;
constexpr double RushSeconds = 0.55;
// 이 시각부터 카메라가 멈춰 선다(멎는 데 걸리는 시간 — 초).
constexpr double FarewellStart = 35.6;
constexpr double FarewellSettle = 0.8;

constexpr double Tau = 6.283185307179586;

rocks::Vec3d Direction(const rocks::Vec3d& value) noexcept {
    const auto direction = value.TryNormalize();
    return direction ? direction.Value() : rocks::Vec3d(1.0, 0.0, 0.0);
}

// forward를 보고 up 쪽이 위인 회전이다. 코스의 up은 forward와 나란하지 않다.
rocks::Quatd Facing(const rocks::Vec3d& forward, const rocks::Vec3d& up) noexcept {
    const rocks::Vec3d side = Direction(rocks::Cross(up, forward));
    const rocks::Vec3d top = rocks::Cross(forward, side);
    const auto rotation = rocks::Quatd::TryFromRotationMatrix(
        rocks::Mat4d::FromRows(rocks::Vec4d(forward, 0.0), rocks::Vec4d(side, 0.0),
                               rocks::Vec4d(top, 0.0), rocks::Vec4d(0.0, 0.0, 0.0, 1.0)));
    return rotation ? rotation.Value() : rocks::Quatd::Identity();
}

// 구르기를 뺀 기체의 축이다. 위쪽은 느끼는 무게의 반대다(가속 + 중력을 버티는 힘).
struct Frame {
    rocks::Vec3d location;
    rocks::Vec3d forward;
    rocks::Vec3d up;
};

Frame FrameAt(double seconds) noexcept {
    const SkyCarrierSample sample = SkyCarrierAlong(CoursePath, seconds);
    Frame frame;
    frame.location = sample.location;
    frame.forward = Direction(sample.velocity);
    rocks::Vec3d load;
    for (rocks::int32 step = -BankSamples; step <= BankSamples; ++step) {
        const double at = seconds + BankSpread * step / BankSamples;
        load = load + SkyCarrierAlong(CoursePath, at).acceleration +
               rocks::Vec3d(0.0, 0.0, SkyCarrierGravity);
    }

    frame.up = Direction(load - frame.forward * rocks::Dot(load, frame.forward));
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
    const Frame frame = FrameAt(gate.seconds);
    SkyCarrierRing ring;
    ring.pose.location = origin + frame.location;
    ring.pose.rotation = Facing(frame.forward, frame.up);
    ring.radius = gate.radius;
    ring.seconds = gate.seconds;
    return ring;
}

rocks::uint32 SkyCarrierRingsPassed(double seconds) noexcept {
    rocks::uint32 count = 0;
    while (count < SkyCarrierCourseRings && Gates[count].seconds <= seconds) {
        ++count;
    }

    return count;
}

double SkyCarrierSinceRing(double seconds) noexcept {
    const rocks::uint32 passed = SkyCarrierRingsPassed(seconds);
    return passed == 0 ? -1.0 : seconds - Gates[passed - 1].seconds;
}

SkyCarrierPose SkyCarrierCoursePoseAt(const rocks::Vec3d& origin, rocks::uint32 index,
                                      double seconds) noexcept {
    const double at = index == 0 ? seconds : seconds + RivalLead;
    const Frame frame = FrameAt(at);
    SkyCarrierPose pose;
    pose.location = origin + frame.location;
    pose.rotation = Facing(frame.forward, frame.up);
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
    return SkyCarrierAlong(CoursePath, seconds).velocity.Length();
}

ShowcaseTourPose SkyCarrierCourseCameraAt(const rocks::Vec3d& origin, double seconds) noexcept {
    // 배웅: 카메라의 시각만 느려지다 멎는다(속도가 끊기지 않는다).
    const double past = rocks::math::Max(seconds - FarewellStart, 0.0);
    const double held =
        seconds - past +
        FarewellSettle * (1.0 - rocks::platform::PlatformMath::Exp(-past / FarewellSettle));
    const Frame follow = FrameAt(held - ChaseLag);
    const Frame pilot = FrameAt(seconds);
    const rocks::Vec3d eye =
        FrameAt(held).location - follow.forward * ChaseBack + follow.up * ChaseUp;
    // 멈춰 선 카메라는 기체를 보고, 쫓는 동안은 기체 앞을 본다.
    const double farewell = rocks::math::SmoothStep(0.0, 1.5, past);
    const rocks::Vec3d target =
        pilot.location + pilot.forward * (ChaseLookAhead * (1.0 - farewell));
    const rocks::Vec3d up =
        Direction(follow.up * (1.0 - farewell) + rocks::Vec3d(0.0, 0.0, 1.0) * farewell);
    ShowcaseTourPose camera;
    camera.location = origin + eye;
    // 단위 회전이라 실패하지 않는다.
    const auto rotation =
        rocks::Rotator<double>::TryFromQuaternion(Facing(Direction(target - eye), up));
    if (rotation) {
        camera.rotation = rotation.Value();
    }

    double rush = 0.0;
    for (const Gate& gate : Gates) {
        const double since = (seconds - gate.seconds) / RushSeconds;
        rush += rocks::platform::PlatformMath::Exp(-since * since);
    }

    camera.fieldOfView = ChaseFieldOfView + RushFieldOfView * rush * (1.0 - farewell);
    return camera;
}

} // namespace sandbox
