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

// 지나는 순간의 앞뒤로 보이는 시간(초)이다. 초속 150 m 이상이라 이보다 멀면 점으로 보인다.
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
    // 배 밑면을 배경으로 두 대가 몸을 세워 가로지른다.
    {0,
     37.0,
     {8500.0, 6900.0, -13300.0},
     {-10500.0, 13400.0, 1500.0},
     {0.0, 0.0, 900.0},
     64.0,
     14.0},
    {1,
     37.45,
     {9500.0, 8200.0, -15000.0},
     {-10500.0, 13400.0, 1500.0},
     {0.0, 0.0, 900.0},
     48.0,
     30.0},
    // 갑판에 선 카메라 위를 좌현 뒤에서 낮게 지나 함수 쪽으로 솟는다.
    {0, 86.5, {1500.0, 300.0, 1700.0}, {17000.0, 9000.0, 0.0}, {0.0, 0.0, 2600.0}, 16.0, 10.0},
    {1, 87.1, {1500.0, -900.0, 2300.0}, {17000.0, 9000.0, 0.0}, {0.0, 0.0, 2600.0}, 22.0, 12.0},
    // 편대를 보는 카메라 바로 앞을 한 대가 옆으로 구르며 지난다.
    {0,
     103.0,
     {-9200.0, 9300.0, 3300.0},
     {13200.0, 6900.0, 1700.0},
     {0.0, 0.0, 900.0},
     -40.0,
     150.0},
};

rocks::Vec3d Of(const double (&value)[3]) noexcept {
    return rocks::Vec3d(value[0], value[1], value[2]);
}

} // namespace

bool SkyCarrierFlybyAt(const rocks::Vec3d& origin, rocks::uint32 wing, double lapSeconds,
                       SkyCarrierPose& pose) noexcept {
    const double lap = SkyCarrierTourLapSeconds();
    const double seconds = rocks::math::Fmod(rocks::math::Max(lapSeconds, 0.0), lap);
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
