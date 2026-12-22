// 움직임 가시화 PS 둘(motion blur·재투영)이 같이 쓰는 입력과 velocity 읽기다(Docs/Design/Renderer 51.6.8절 PP3d).
// 상수 블록은 VisualizeMotion(C++ VisualizeMotionConstants)이다.
#pragma once

#include "/Engine/Generated/RendererShaders/VisualizeMotionConstants.rsh"
#include "/Engine/Private/BasePass/VelocityEncoding.rsh"

Texture2D<float> SceneDepthTexture;
Texture2D<float4> SceneVelocityTexture;

struct VisualizedMotion {
    // 이전 자리에서 지금 자리로 온 viewport UV 벡터다.
    float2 delta;
    // velocity pass가 쓴 값인가다. 아니면 카메라 움직임으로 구했다.
    bool written;
    float deviceZ;
};

float4 VisualizeMotionClip(float2 uv, float deviceZ) {
    return float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, deviceZ, 1.0);
}

// 화면 자리 uv([0, 1])의 움직임이다. 깊이·velocity는 출력과 크기가 다를 수 있다(temporal upsampling).
VisualizedMotion LoadVisualizedMotion(float2 uv) {
    const int4 rect = VisualizeMotion.depthRect;
    const int2 texel = rect.xy + clamp(int2(floor(uv * float2(rect.zw))), int2(0, 0), rect.zw - 1);
    const float deviceZ = SceneDepthTexture.Load(int3(texel, 0));
    const float2 encoded = SceneVelocityTexture.Load(int3(texel, 0)).xy;
    const float4 clip = VisualizeMotionClip(uv, deviceZ);
    const float2 camera = EncodeVelocity(clip, mul(clip, VisualizeMotion.clipToPrevClip));
    VisualizedMotion motion;
    motion.written = VisualizeMotion.options.w != 0 && encoded.x < VelocityNotWrittenMarker;
    // 직교 view의 카메라 움직임은 motion blur처럼 깊이로 줄인다(MotionBlurFlatten.rsf).
    motion.delta = motion.written ? -encoded : -camera * (VisualizeMotion.options.z != 0 ? deviceZ : 1.0);
    motion.deviceZ = deviceZ;
    return motion;
}
