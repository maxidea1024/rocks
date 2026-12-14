#include "DragonFlight.h"

#include <math.h>

namespace breakwater {

namespace {

// 제작 좌표(m)의 비행 제어점과 비룡 기준 카메라 오프셋이다. 카메라를 회전에 종속시키지
// 않아 급선회할 때에도 수평선과 추적 속도가 안정적이다.
struct Key {
    double east, north, up;
    double dx, dy, dz;
};

constexpr Key Route[] = {
    // 시장 지붕과 다리 사이로 내려가 동쪽 숲으로 돌아 나간다.
    {-39, -37, 37, 30, -21, 4},
    {-4, -37, 22, 4, -37, 12},
    {32, -37, 27, -28, -25, 13},
    {72, -28, 44, -36, 3, 6},
    {88, 12, 52, -25, 28, 3},
    // 상류를 따라 북쪽 능선을 넘고 서쪽 숲을 스친다.
    {66, 47, 33, 6, 37, 7},
    {38, 78, 37, 32, 19, 10},
    {-7, 88, 47, 37, -6, 7},
    {-52, 71, 41, 17, 33, 3},
    {-80, 37, 34, -15, 34, 9},
    {-75, -5, 30, -37, 6, 12},
    // 벌목지에서 남쪽으로 꺾어 하류를 가로지른다.
    {-57, -47, 43, -32, -20, 2},
    {-35, -88, 45, -1, -37, 0},
    {15, -97, 36, 31, -21, 6},
    {43, -71, 32, 35, 9, 10},
    {12, -53, 24, 31, -17, 17},
    // 물길에서 급상승해 성채를 넘고 북서쪽으로 활공한다.
    {2, -22, 40, 6, -38, 11},
    {8, 10, 78, -30, -27, 8},
    {-4, 49, 67, -36, 5, -3},
    {-43, 62, 46, -19, 33, 0},
    {-74, 43, 42, 16, 33, 5},
    {-87, 15, 46, 35, 13, 5},
    {-89, -16, 53, 35, -12, 4},
    {-69, -36, 47, 29, -24, 3}};
constexpr int Count = sizeof(Route) / sizeof(Route[0]);
constexpr double Interval = DragonPeriod / Count;
constexpr double Degrees = 57.29577951308232;

// 주기 3차 B-스플라인의 위치와 두 도함수. 경계에서도 속도와 가속도가 이어진다.
struct Axis {
    double value;
    double speed;
    double acceleration;
};

} // namespace

DragonPose DragonAt(double seconds) noexcept {
    const double time = fmod(seconds, DragonPeriod);
    const double u = (time < 0 ? time + DragonPeriod : time) / Interval;
    const int i = static_cast<int>(u);
    const double t = u - i;
    const auto sample = [&](double Key::* field) noexcept {
        const double a = Route[(i + Count - 1) % Count].*field;
        const double b = Route[i % Count].*field;
        const double c = Route[(i + 1) % Count].*field;
        const double d = Route[(i + 2) % Count].*field;
        const double linear = (c - a) / 2;
        const double quadratic = (a - 2 * b + c) / 2;
        const double cubic = (d - 3 * c + 3 * b - a) / 6;
        return Axis{(a + 4 * b + c) / 6 + t * (linear + t * (quadratic + t * cubic)),
                    (linear + t * (2 * quadratic + 3 * t * cubic)) / Interval,
                    (2 * quadratic + 6 * t * cubic) / (Interval * Interval)};
    };
    const Axis x = sample(&Key::north);
    const Axis y = sample(&Key::east);
    const Axis z = sample(&Key::up);
    const double speed = hypot(x.speed, y.speed);
    const double lateral =
        (x.speed * y.acceleration - y.speed * x.acceleration) / fmax(0.01, speed);
    // 메시의 정면이 -X이므로 양력을 받은 바깥 날개와 기수의 회전 부호도 뒤집는다.
    const double bank = -32 * tanh(lateral / 6);
    const double pitch = -Degrees * atan2(z.speed, speed);
    const double yaw = Degrees * atan2(y.speed, x.speed) - 180;
    const double dx = sample(&Key::dy).value;
    const double dy = sample(&Key::dx).value;
    const double dz = sample(&Key::dz).value;
    const Shot camera{100 * (x.value + dx),      100 * (y.value + dy),
                      100 * (z.value + dz),      -Degrees * atan2(dz, hypot(dx, dy)),
                      Degrees * atan2(-dy, -dx), 75};
    return {100 * x.value, 100 * y.value, 100 * z.value + 24 * cos(3.141592653589793 * time),
            pitch,         yaw,           bank,
            camera};
}

} // namespace breakwater
