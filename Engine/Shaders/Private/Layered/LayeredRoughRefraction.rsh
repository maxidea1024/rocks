// 겉층의 거친 굴절이다(Docs/Design/LayeredSurface 11.2절 — UE Substrate opaque rough refraction). 거친 겉층 아래에서
// 올라온 빛은 겉층의 두께와 거칠기만큼 퍼진다. base pass가 퍼짐을 산란 단어 하나에 담고, 흐리는 pass
// (LayeredRoughRefraction.rsf)가 읽는다. CPU 참조는 Renderer/LayeredRoughRefraction.h다.
//
// 사용 예:
//   const LayeredRoughLayer layer = LayeredRoughLayerOf(root);
//   data.scatter.x = PackLayeredRoughLayer(layer);
#pragma once

#include "/Engine/Private/Distortion/RoughRefractionCommon.rsh"
#include "/Engine/Private/Layered/LayeredOperators.rsh"

// half float에 담는 표준 편차(cm)의 상한이다.
static const float LayeredRoughMaximumDeviation = 65504.0;

struct LayeredRoughLayer {
    // 겉층이 덮은 비율이다. 이만큼 흐린 빛을 쓴다.
    float coverage;
    // 겉층을 지난 빛의 표준 편차(cm)다.
    float deviation;
};

LayeredRoughLayer LayeredRoughLayerOf(LayeredNode root) {
    LayeredRoughLayer layer;
    layer.coverage = saturate(root.topCoverage);
    layer.deviation = RoughRefractionDeviation(root.topRoughness) * root.thickness;
    return layer;
}

uint PackLayeredRoughLayer(LayeredRoughLayer layer) {
    return uint(saturate(layer.coverage) * 65535.0 + 0.5) |
           (f32tof16(min(layer.deviation, LayeredRoughMaximumDeviation)) << 16);
}

LayeredRoughLayer UnpackLayeredRoughLayer(uint word) {
    LayeredRoughLayer layer;
    layer.coverage = float(word & 0xFFFFu) / 65535.0;
    layer.deviation = f16tof32(word >> 16);
    return layer;
}
