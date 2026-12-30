#include "SkyCarrierFlyby.h"

#include "SkyCarrierTour.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>

namespace sandbox {

namespace {

// 가로지르기 하나다. 위치는 point + velocity·dt + acceleration·dt²/2이고 dt는 second와의 차이다.
struct Flyby {
    rocks::uint32 wing;
    double second;
    // 항모 원점 기준 cm, cm/s, cm/s²다.
    double point[3];
    double velocity[3];
    double acceleration[3];
    // second에서의 기울임(도)과 기울임 속도(도/초)다. +는 오른쪽 날개가 내려간다.
    double roll;
    double rollRate;
};

// 완만하게 휘어 지나는 길 하나다. 속력은 그대로이고 seconds 동안 기수 방향이 turn만큼 매끄럽게
// 돈다(앞뒤로는 곧게 난다). 기울기와 기수 들기는 선회 가속에서 나온다.
struct Turn {
    rocks::uint32 wing;
    // 선회의 한가운데 시각이다.
    double second;
    // 그 시각의 자리(항모 원점 기준 cm)와 속력(cm/s)이다.
    double point[3];
    double speed;
    // 선회 전의 방위와 도는 각(도, +는 오른쪽), 도는 데 걸리는 시간(초)이다.
    double yaw;
    double turn;
    double seconds;
    // 선회 전과 뒤의 상승각(도)이다.
    double climb[2];
};

// 기체는 선회보다 이만큼(초) 먼저 눕는다.
constexpr double BankLead = 0.18;
// 기울기를 정하는 위쪽 가속(cm/s²)이다. 중력의 다섯 배로 두어 진로가 휘는 만큼만 눕는다.
constexpr double BankLift = 5000.0;
// 이 가속(cm/s²)으로 돌 때 기수를 이만큼(도) 안쪽으로 든다.
constexpr double PullAcceleration = 17000.0;
constexpr double PullDegrees = 9.0;
// 자리를 구하는 적분(Simpson)의 구간 수다. 4초에 오차가 1 cm보다 작다.
constexpr rocks::uint32 TurnSteps = 32;
constexpr double RadiansPerDegree = 0.017453292519943295;

// 지나는 순간의 앞뒤로 보이는 시간(초)이다. 초속 100 m 이상이라 이보다 멀면 화면 밖이다.
constexpr double FlybyHalfSeconds = 4.0;

// 값은 투어 카메라에 투영해 정했다: 카메라에서 15 m 이상, 선체에서 12 m 이상 떨어진다. 투어의
// 장면이나 배의 부상 시간을 바꾸면 함께 고친다.
constexpr Flyby Flybys[] = {
    // 배가 나오기 전, 한 대가 구름을 뚫고 카메라 앞을 비스듬히 솟는다.
    {0,
     9.0,
     {23500.0, -10600.0, -76900.0},
     {6200.0, 13700.0, 7000.0},
     {0.0, 0.0, -900.0},
     25.0,
     70.0},
    // 두 대가 카메라 머리 위를 스쳐 떠오르는 배로 날아간다.
    {0,
     19.5,
     {26500.0, -13300.0, -71800.0},
     {-19500.0, 1500.0, 900.0},
     {0.0, -900.0, 1300.0},
     -12.0,
     -16.0},
    {1,
     20.0,
     {26500.0, -11000.0, -71000.0},
     {-19500.0, -300.0, 1000.0},
     {0.0, -1500.0, 1500.0},
     8.0,
     -22.0},
    // 갑판에 선 카메라 위를 좌현 뒤에서 낮게 지나 함수 쪽으로 솟는다.
    {0, 86.5, {1500.0, 300.0, 1700.0}, {17000.0, 9000.0, 0.0}, {0.0, 0.0, 2600.0}, 16.0, 10.0},
    {1, 87.1, {1500.0, -900.0, 2300.0}, {17000.0, 9000.0, 0.0}, {0.0, 0.0, 2600.0}, 22.0, 12.0},
    // 편대를 보는 카메라 바로 앞을 한 대가 옆으로 구르며 지난다.
    {0,
     99.5,
     {-9200.0, 9300.0, 3300.0},
     {13200.0, 6900.0, 1700.0},
     {0.0, 0.0, 900.0},
     -40.0,
     150.0},
};

// 배 밑면을 올려다보는 장면(28–52초)에서 지나는 셋이다. 곧은 길은 밋밋하고 크게 돌면 기체가
// 가벼워 보여, 화면을 가로지르는 동안 40도 남짓만 휜다. 값은 Flybys와 같은 방법으로 정했다.
constexpr Turn Turns[] = {
    // 두 대가 화면 왼쪽 아래에서 오른쪽 위로, 왼쪽으로 휘며 배 밑을 지난다.
    {0, 37.0, {5740.0, 8220.0, -9660.0}, 13500.0, 0.0, -44.0, 4.0, {0.0, 0.0}},
    {1, 37.45, {6000.0, 9300.0, -11000.0}, 13500.0, 2.0, -44.0, 4.2, {0.0, 0.0}},
    // 한 대가 화면 오른쪽 아래에서 카메라 곁을 지나 왼쪽 위로, 오른쪽으로 휘며 빠져나간다.
    {0, 46.3, {5110.0, 8350.0, -4100.0}, 13500.0, 72.0, 44.0, 4.2, {-1.0, -2.0}},
};

rocks::Vec3d Of(const double (&value)[3]) noexcept {
    return rocks::Vec3d(value[0], value[1], value[2]);
}

// 0에서 1까지 가는 곡선이다. 양 끝에서 기울기와 휘어짐이 0이라 선회 가속이 끊기지 않는다.
double Smoother(double t) noexcept {
    const double x = rocks::math::Clamp(t, 0.0, 1.0);
    return x * x * x * (10.0 - 15.0 * x + 6.0 * x * x);
}

rocks::Vec3d VelocityOf(const Turn& turn, double dt) noexcept {
    const double done = Smoother(dt / turn.seconds + 0.5);
    const double yaw = (turn.yaw + turn.turn * done) * RadiansPerDegree;
    const double climb = rocks::math::Lerp(turn.climb[0], turn.climb[1], done) * RadiansPerDegree;
    const double level = rocks::math::Cos(climb);
    return rocks::Vec3d(level * rocks::math::Cos(yaw), level * rocks::math::Sin(yaw),
                        rocks::math::Sin(climb)) *
           turn.speed;
}

// 옆으로 당기는 가속(cm/s²)이다. +는 오른쪽이다.
double SideAccelerationOf(const Turn& turn, double dt) noexcept {
    const double x = rocks::math::Clamp(dt / turn.seconds + 0.5, 0.0, 1.0);
    const double rate = 30.0 * x * x * (1.0 - x) * (1.0 - x) * turn.turn / turn.seconds;
    return turn.speed * rate * RadiansPerDegree;
}

SkyCarrierPose PoseOf(const Turn& turn, double dt) noexcept {
    const double step = dt / TurnSteps;
    rocks::Vec3d sum = VelocityOf(turn, 0.0) + VelocityOf(turn, dt);
    for (rocks::uint32 index = 1; index < TurnSteps; ++index) {
        sum = sum + VelocityOf(turn, step * index) * (index % 2 == 1 ? 4.0 : 2.0);
    }

    SkyCarrierPose pose;
    pose.location = Of(turn.point) + sum * (step / 3.0);
    rocks::Rotator<double> rotation = rocks::Rotator<double>::FromDirection(VelocityOf(turn, dt));
    rotation.roll =
        rocks::math::Atan2(SideAccelerationOf(turn, dt + BankLead), BankLift) / RadiansPerDegree;
    const double pull =
        PullDegrees * rocks::math::Abs(SideAccelerationOf(turn, dt)) / PullAcceleration;
    pose.rotation = rotation.ToQuaternion() * rocks::Rotator<double>(pull, 0.0, 0.0).ToQuaternion();
    return pose;
}

} // namespace

bool SkyCarrierFlybyAt(const rocks::Vec3d& origin, rocks::uint32 wing, double lapSeconds,
                       SkyCarrierPose& pose) noexcept {
    const double lap = SkyCarrierTourLapSeconds();
    const double seconds = rocks::math::Fmod(rocks::math::Max(lapSeconds, 0.0), lap);
    for (const Turn& turn : Turns) {
        const double dt = seconds - turn.second;
        if (turn.wing == wing && rocks::math::Abs(dt) <= FlybyHalfSeconds) {
            pose = PoseOf(turn, dt);
            pose.location = pose.location + origin;
            return true;
        }
    }

    for (const Flyby& flyby : Flybys) {
        const double dt = seconds - flyby.second;
        if (flyby.wing != wing || rocks::math::Abs(dt) > FlybyHalfSeconds) {
            continue;
        }

        const rocks::Vec3d acceleration = Of(flyby.acceleration);
        const rocks::Vec3d velocity = Of(flyby.velocity) + acceleration * dt;
        pose.location =
            origin + Of(flyby.point) + Of(flyby.velocity) * dt + acceleration * (0.5 * dt * dt);
        rocks::Rotator<double> rotation = rocks::Rotator<double>::FromDirection(velocity);
        rotation.roll = flyby.roll + flyby.rollRate * dt;
        pose.rotation = rotation.ToQuaternion();
        return true;
    }

    return false;
}

} // namespace sandbox
