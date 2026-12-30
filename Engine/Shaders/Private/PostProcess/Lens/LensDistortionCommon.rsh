// 렌즈 왜곡 LUT(LensDistortionLut.rsf)를 읽는 식이다(Docs/Design/Renderer 51.7.5절 PP4c — UE LensDistortion.ush).
// PostProcess/PostCommon.rsh를 먼저 include한다.
#pragma once

// 왜곡한 화면의 UV에 보이는 곧은 화면의 UV다. [0, 1] 밖이면 화면 밖이라 보이는 것이 없다.
float2 LensUndistortUv(Texture2D<float4> lut, float2 lutSize, float2 uv) {
    return uv + PostSampleClamped(lut, lutSize, uv).zw;
}

// 곧은 화면의 UV가 왜곡한 화면에서 보이는 UV다(위의 역).
float2 LensDistortUv(Texture2D<float4> lut, float2 lutSize, float2 uv) {
    return uv + PostSampleClamped(lut, lutSize, uv).xy;
}

// UV가 화면 안이면 1, 밖이면 0이다.
float LensInsideScreen(float2 uv) {
    const float2 inside = step(float2(0.0, 0.0), uv) * step(uv, float2(1.0, 1.0));
    return inside.x * inside.y;
}
