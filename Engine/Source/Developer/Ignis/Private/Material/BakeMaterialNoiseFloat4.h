#pragma once

// Noise 이식이 쓰는 HLSL float4다(BakeMaterialNoiseMath.h 식이 다룬다).
namespace rocks::bake_material_noise {

struct NoiseFloat4 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;
};

} // namespace rocks::bake_material_noise
