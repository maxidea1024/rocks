#include <Audio/Noise.h>

#include <Platform/PlatformMath.h>

// 잡음 DSP다(Docs/Design/AudioSystem 3.57.37절).
namespace rocks::audio {

namespace {

// CCRMA 1/f 필터 계수다(UE FPinkNoise — JOS "1/f noise").
constexpr float PinkFeedForward[4] = {0.049922035f, -0.095993537f, 0.050612699f, -0.004408786f};
constexpr float PinkFeedBack[3] = {-2.494956002f, 2.017265875f, -0.522189400f};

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

} // namespace

float PinkNoise::Next() noexcept {
    const float input = white_.Next();
    const float output = PinkFeedForward[0] * input + PinkFeedForward[1] * inputs_[0] +
                         PinkFeedForward[2] * inputs_[1] + PinkFeedForward[3] * inputs_[2] -
                         PinkFeedBack[0] * outputs_[0] - PinkFeedBack[1] * outputs_[1] -
                         PinkFeedBack[2] * outputs_[2];
    inputs_[2] = inputs_[1];
    inputs_[1] = inputs_[0];
    inputs_[0] = input;
    outputs_[2] = outputs_[1];
    outputs_[1] = outputs_[0];
    outputs_[0] = output;
    return output;
}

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

float PerlinLayers(float x, uint32 layers) noexcept {
    layers = layers < 1 ? 1 : (layers > MaxPerlinLayers ? MaxPerlinLayers : layers);
    float sum = 0.0f;
    float weight = 0.0f;
    float scale = 1.0f;
    for (uint32 layer = 0; layer < layers; ++layer) {
        sum += PerlinNoise1D(x / scale) * scale;
        weight += scale;
        scale *= 0.5f;
    }

    return sum / weight;
}

} // namespace rocks::audio
