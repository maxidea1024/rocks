#include "Sequence.h"

namespace breakwater {

namespace {

struct Key {
    double seconds;
    Shot shot;
};

// 수평선에서 고개를 내리고 동쪽 출입구로 접근한다. yaw는 180도 경계를 넘어 연속으로 둔다.
// 같은 위치가 이어지는 구간에는 접선이 0이 되어 노출과 간접광을 정지 화면에서 비교할 수 있다.
constexpr Key Path[] = {
    {0, {-5200, -3200, 1150, 9, -79, 85}},      {9, {-4220, -2470, 550, 2, -19, 80}},
    {Coast, {-3090, -1310, 245, 5, 30, 77}},    {23, {-1460, 760, 181, 7, 12, 83}},
    {27, {-470, 1350, 168, 1, -6, 82}},         {28.8, {0, 1350, 168, 2, -28, 87}},
    {31, {340, 1480, 169, 4, -127, 96}},        {35, {340, 1480, 169, 4, -127, 96}},
    {39, {340, 1480, 169, 1, -174, 76}},        {45, {660, 1290, 172, 6, -73, 87}},
    {51, {1520, 810, 205, 8, -126, 81}},        {Hall, {2140, 230, 173, 12, -174, 83}},
    {OpenHall, {2140, 230, 173, 12, -174, 83}}, {76, {2010, 120, 169, 8, -182, 79}},
    {83, {1540, -420, 175, 4, -208, 73}},       {Duration, {1010, -320, 164, 9, -190, 86}},
};

constexpr unsigned Last = sizeof(Path) / sizeof(Path[0]) - 1;
using Field = double Shot::*;

// 비균일 키 간격에 대한 단조 3차 Hermite 보간이다. 방향이 바뀌는 키에서는 오버슈트를 막는다.
double Slope(unsigned i, Field field) noexcept {
    if (i == 0 || i == Last) {
        return 0;
    }

    const double a =
        (Path[i].shot.*field - Path[i - 1].shot.*field) / (Path[i].seconds - Path[i - 1].seconds);
    const double b =
        (Path[i + 1].shot.*field - Path[i].shot.*field) / (Path[i + 1].seconds - Path[i].seconds);
    return a * b > 0 ? 2.0 * a * b / (a + b) : 0;
}

} // namespace

Shot CameraAt(double seconds) noexcept {
    unsigned i = 0;
    if (!(seconds > 0)) {
        return Path[0].shot;
    }

    while (i < Last && seconds >= Path[i + 1].seconds) {
        ++i;
    }

    if (i == Last) {
        return Path[Last].shot;
    }

    const double span = Path[i + 1].seconds - Path[i].seconds;
    const double t = (seconds - Path[i].seconds) / span;
    const double u = 1.0 - t;
    const auto sample = [=](Field field) noexcept {
        const double a = Path[i].shot.*field;
        const double b = Path[i + 1].shot.*field;
        return a + (b - a) * t * t * (3 - 2 * t) +
               span * u * t * (u * Slope(i, field) - t * Slope(i + 1, field));
    };

    return {sample(&Shot::forward), sample(&Shot::right), sample(&Shot::height),
            sample(&Shot::pitch),   sample(&Shot::yaw),   sample(&Shot::fov)};
}

double ApertureAt(double seconds) noexcept {
    constexpr double Start = 58;
    constexpr double End = 68;
    if (!(seconds > Start)) {
        return 0;
    }

    if (seconds >= End) {
        return 1;
    }

    // 양 끝에서 속도와 가속도가 모두 0이다.
    const double t = (seconds - Start) / (End - Start);
    return t * t * t * (10 + t * (6 * t - 15));
}

} // namespace breakwater
