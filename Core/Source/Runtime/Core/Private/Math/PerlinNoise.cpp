#include <Core/Math/PerlinNoise.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

// 1D와 3D Perlin 잡음이다(UE FMath::PerlinNoise1D·3D — Docs/Design/EngineRuntime 37.8.7절).
namespace rocks::math {

namespace {

// UE FMathPerlinHelpers::Permutation(앞 256 — 뒤 256은 같은 값의 반복이다).
constexpr uint8 PerlinPermutation[256] = {
    63,  9,   212, 205, 31,  128, 72,  59,  137, 203, 195, 170, 181, 115, 165, 40,  116, 139, 175,
    225, 132, 99,  222, 2,   41,  15,  197, 93,  169, 90,  228, 43,  221, 38,  206, 204, 73,  17,
    97,  10,  96,  47,  32,  138, 136, 30,  219, 78,  224, 13,  193, 88,  134, 211, 7,   112, 176,
    19,  106, 83,  75,  217, 85,  0,   98,  140, 229, 80,  118, 151, 117, 251, 103, 242, 81,  238,
    172, 82,  110, 4,   227, 77,  243, 46,  12,  189, 34,  188, 200, 161, 68,  76,  171, 194, 57,
    48,  247, 233, 51,  105, 5,   23,  42,  50,  216, 45,  239, 148, 249, 84,  70,  125, 108, 241,
    62,  66,  64,  240, 173, 185, 250, 49,  6,   37,  26,  21,  244, 60,  223, 255, 16,  145, 27,
    109, 58,  102, 142, 253, 120, 149, 160, 124, 156, 79,  186, 135, 127, 14,  121, 22,  65,  54,
    153, 91,  213, 174, 24,  252, 131, 192, 190, 202, 208, 35,  94,  231, 56,  95,  183, 163, 111,
    147, 25,  67,  36,  92,  236, 71,  166, 1,   187, 100, 130, 143, 237, 178, 158, 104, 184, 159,
    177, 52,  214, 230, 119, 87,  114, 201, 179, 198, 3,   248, 182, 39,  11,  152, 196, 113, 20,
    232, 69,  141, 207, 234, 53,  86,  180, 226, 74,  150, 218, 29,  133, 8,   44,  123, 28,  146,
    89,  101, 154, 220, 126, 155, 122, 210, 168, 254, 162, 129, 33,  18,  209, 61,  191, 199, 157,
    245, 55,  164, 167, 215, 246, 144, 107, 235};

// 기울기 배율이다(UE Grad1Scales — −8/8 … −1/8, 1/8 … 8/8).
constexpr float PerlinGradientScales[16] = {-1.0f,  -0.875f, -0.75f, -0.625f, -0.5f,  -0.375f,
                                            -0.25f, -0.125f, 0.125f, 0.25f,   0.375f, 0.5f,
                                            0.625f, 0.75f,   0.875f, 1.0f};

constexpr uint32 PerlinPeriodMask = 255;
constexpr uint32 PerlinGradientMask = 15;

float PerlinFade(float x) noexcept {
    return x * x * x * (x * (x * 6.0f - 15.0f) + 10.0f);
}

// 좌표 하나의 칸과 칸 안의 자리다.
struct PerlinAxis {
    explicit PerlinAxis(double x) noexcept {
        const double floored = platform::PlatformMath::Floor(x);
        cell = static_cast<uint32>(static_cast<int64>(floored)) & PerlinPeriodMask;
        local = static_cast<float>(x - floored);
        fade = PerlinFade(local);
    }

    uint32 cell = 0;
    float local = 0.0f;
    float fade = 0.0f;
};

uint32 PerlinHash(uint32 at) noexcept {
    return PerlinPermutation[at & PerlinPeriodMask];
}

// 칸 꼭짓점의 기울기와 그 꼭짓점에서 잰 자리의 내적이다(UE Grad3). 정육면체 모서리의 가운데 열둘과
// 사면체의 꼭짓점 넷이다.
float PerlinGradient3D(uint32 hash, float x, float y, float z) noexcept {
    switch (hash & PerlinGradientMask) {
    case 0:
        return x + z;
    case 1:
    case 12:
        return x + y;
    case 2:
        return y + z;
    case 3:
    case 13:
        return -x + y;
    case 4:
        return -x + z;
    case 5:
        return -x - y;
    case 6:
    case 14:
        return -y + z;
    case 7:
        return x - y;
    case 8:
        return x - z;
    case 9:
        return y - z;
    case 10:
        return -x - z;
    default:
        return -y - z;
    }
}

} // namespace

float PerlinNoise1D(float x) noexcept {
    const float floored = platform::PlatformMath::Floor(x);
    const auto cell = static_cast<uint32>(static_cast<int64>(floored)) & PerlinPeriodMask;
    const float local = x - floored;
    const uint32 a = PerlinPermutation[cell];
    const uint32 b = PerlinPermutation[(cell + 1) & PerlinPeriodMask];
    const float left = PerlinGradientScales[a & PerlinGradientMask] * local;
    const float right = PerlinGradientScales[b & PerlinGradientMask] * (local - 1.0f);
    return 2.0f * (left + (right - left) * PerlinFade(local));
}

float PerlinNoise3D(const Vec3d& place) noexcept {
    const PerlinAxis x(place.x);
    const PerlinAxis y(place.y);
    const PerlinAxis z(place.z);
    // z가 낮은 면과 높은 면의 값이다.
    const auto layer = [&](uint32 up) noexcept {
        const auto edge = [&](uint32 side) noexcept {
            const auto corner = [&](uint32 along) noexcept {
                const uint32 hash = PerlinHash(
                    PerlinHash(PerlinHash(x.cell + along) + y.cell + side) + z.cell + up);
                return PerlinGradient3D(hash, x.local - static_cast<float>(along),
                                        y.local - static_cast<float>(side),
                                        z.local - static_cast<float>(up));
            };
            return Lerp(corner(0), corner(1), x.fade);
        };
        return Lerp(edge(0), edge(1), y.fade);
    };
    // UE가 결과를 (−1, 1)에 맞추려고 곱하는 값이다.
    constexpr float RangeScale = 0.97f;
    return Clamp(RangeScale * Lerp(layer(0), layer(1), z.fade), -1.0f, 1.0f);
}

} // namespace rocks::math
