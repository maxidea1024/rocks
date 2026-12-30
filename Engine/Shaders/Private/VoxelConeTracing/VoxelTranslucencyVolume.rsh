// VoxelConeTracing 반투명 GI 볼륨의 froxel 격자다(Docs/Design/Renderer 36.4e절 VC7a — CPU 짝 Renderer/VoxelConeTracing.h
// VoxelTranslucency*). 격자 픽셀 32, 깊이 분포 slice(z) = log2(z × 0.01 + 1) × 4(z는 view 깊이 cm), 슬라이스 26이다. 볼륨은
// 슬라이스를 가로로 붙인 2D(폭 격자 X × 26, 높이 격자 Y — texel (s × 격자 X + x, y))다.
#pragma once

static const float VoxelTranslucencyPixelSize = 32.0;
static const uint VoxelTranslucencySliceCount = 26u;
static const float VoxelTranslucencyDepthScale = 0.01;
static const float VoxelTranslucencySlicesPerOctave = 4.0;

// view 깊이의 연속 슬라이스 좌표다.
float VoxelTranslucencySliceOf(float viewDepth) {
    return log2(max(viewDepth, 0.0) * VoxelTranslucencyDepthScale + 1.0) * VoxelTranslucencySlicesPerOctave;
}

// 슬라이스 좌표의 view 깊이다(셀 s 중심은 s + 0.5).
float VoxelTranslucencySliceDepth(float slice) {
    return (exp2(slice / VoxelTranslucencySlicesPerOctave) - 1.0) / VoxelTranslucencyDepthScale;
}
