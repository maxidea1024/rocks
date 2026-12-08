#include <Audio/Noise.h>

#include <Core/Math/PerlinNoise.h>
#include <Platform/PlatformMath.h>

// 잡음 DSP다(Docs/Design/AudioSystem 3.57.37절).
namespace rocks::audio {

namespace {

// CCRMA 1/f 필터 계수다(UE FPinkNoise — JOS "1/f noise").
constexpr float PinkFeedForward[4] = {0.049922035f, -0.095993537f, 0.050612699f, -0.004408786f};
constexpr float PinkFeedBack[3] = {-2.494956002f, 2.017265875f, -0.522189400f};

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

float PerlinLayers(float x, uint32 layers) noexcept {
    layers = layers < 1 ? 1 : (layers > MaxPerlinLayers ? MaxPerlinLayers : layers);
    float sum = 0.0f;
    float weight = 0.0f;
    float scale = 1.0f;
    for (uint32 layer = 0; layer < layers; ++layer) {
        sum += math::PerlinNoise1D(x / scale) * scale;
        weight += scale;
        scale *= 0.5f;
    }

    return sum / weight;
}

} // namespace rocks::audio
