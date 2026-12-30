// 다층 표면의 연산 트리 셈이다(Docs/Design/LayeredSurface 8.6절 — UE SubstrateTree.ush). 번역기는 트리
// 모양을 알고 있으므로 구조체로 된 트리를 돌지 않고 마디마다 이 함수를 부르는 코드를 낸다.
//
// 1. 잎에서 뿌리로: closure마다 LayeredSlabNode, 연산마다 WeightNode·VerticalNode·HorizontalNode·AddNode.
// 2. 잎에서 뿌리로 한 번 더: closure의 자리를 PlaceWeight(가로 섞기·더하기의 몫 포함)와 PlaceBelow(세로
//    층의 아래쪽)로 고친다.
//
// 사용 예(top 아래에 base):
//   const LayeredNode topNode = LayeredSlabNode(top, topCoverage, NoV, topSpecular, 1.0);
//   LayeredPlacement basePlacement = BeginLayeredPlacement(baseCoverage, base.roughness);
//   PlaceBelow(basePlacement, topNode, true);
//   base.weight = basePlacement.weight;
#pragma once

#include "/Engine/Private/Layered/LayeredSurfaceTypes.rsh"
#include "/Engine/Private/Math/LobeVariance.rsh"
#include "/Engine/Private/Math/ScalarMath.rsh"

// 0 나눔을 막는 값이다.
static const float LayeredEpsilon = 1.0e-10;
// 부피 slab은 두께 1 m로 바꿔 계산한다(UE SUBSTRATE_SIMPLEVOLUME_THICKNESS_CM).
static const float LayeredVolumeThicknessCm = 100.0;
static const float LayeredCentimeterToMeter = 0.01;
static const float LayeredMinimumMeanFreePath = 1.0e-9;
static const float LayeredMinimumExtinction = 1.0e-6;
static const float LayeredMinimumNoV = 1.0e-4;
// 불투명 확산에서 부피로 넘어가는 MFP(m) 구간이다: 4 cm에서 시작해 1/3 m 뒤에 끝난다.
static const float LayeredVolumeBlendStart = 0.04;
static const float LayeredVolumeBlendRate = 3.0;
static const float LayeredMaximumDielectricF0 = 0.99;

// 연산 트리의 마디 하나(closure나 연산의 결과)다. throughput·transmittance는 덮인 부분의 값이다.
struct LayeredNode {
    float coverage;
    // 시선 방향과 법선 방향으로 통과하는 빛이다.
    float3 throughput;
    float3 transmittance;
    // 이 마디를 지나 올라오는 빛의 퍼짐(lobe 분산)이다.
    float variance;
    // 거친 굴절(11.2절)의 입력이다: 아래층까지의 두께(cm), 맨 위 겉층의 coverage와 거칠기. 맨 아래 closure는 셋 다
    // 0이다.
    float thickness;
    float topCoverage;
    float topRoughness;
};

// closure 하나가 전체에서 차지하는 자리다.
struct LayeredPlacement {
    float3 weight;
    float coverage;
    float3 transmittanceAbove;
    float coverageAbove;
    // 최상층 데이터(법선·거칠기 하나로 읽는 기능용)에 주는 무게다.
    float topWeight;
    float roughness;
};

// 두께가 다른 slab의 MFP를 부피 계산 두께로 바꾼다. 두꺼울수록 MFP가 짧아진다.
float3 RescaleLayeredMeanFreePath(float3 meanFreePath, float thickness) {
    return max(meanFreePath * (LayeredVolumeThicknessCm / max(thickness, LayeredEpsilon)), 0.0);
}

// 바닥이 아닌 slab은 화면 공간 산란을 쓸 수 없으므로 얇은 부피가 된다.
void PrepareLayeredSlab(inout LayeredSlab slab, bool isBottom) {
    const bool volume = LayeredScatterKind(slab.state) == LayeredScatterSimpleVolume;
    if (HasLayeredState(slab.state, LayeredStateMeanFreePath) && (!isBottom || volume)) {
        slab.meanFreePath = RescaleLayeredMeanFreePath(slab.meanFreePath, slab.thickness);
        slab.state = WithLayeredScatterKind(slab.state, LayeredScatterSimpleVolume);
    }
}

// 매질 안 시선의 cos이다. 공기에서 F0가 뜻하는 굴절률의 매질로 꺾는다. 꺾지 않으면 비스듬한 시선의
// 경로가 끝없이 길어진다.
float LayeredRefractedNoV(float f0, float NoV) {
    const float ior = 2.0 / (1.0 - sqrt(min(f0, LayeredMaximumDielectricF0))) - 1.0;
    return sqrt(saturate(1.0 - (1.0 - NoV * NoV) / (ior * ior)));
}

float3 LayeredVolumeTransmittance(float3 meanFreePathMeters, float NoV) {
    const float3 extinction = max(1.0 / max(meanFreePathMeters, LayeredMinimumMeanFreePath), LayeredMinimumExtinction);
    return exp(-extinction / max(abs(NoV), LayeredMinimumNoV));
}

// 확산 표면(0)과 부피(1)의 비율이다. MFP가 짧은 부피는 불투명한 확산 표면으로 본다.
float LayeredVolumeBlend(float3 meanFreePathMeters) {
    const float longest = max(meanFreePathMeters.x, max(meanFreePathMeters.y, meanFreePathMeters.z));
    const float ratio = saturate((longest - LayeredVolumeBlendStart) * LayeredVolumeBlendRate);
    return ratio * ratio;
}

// slab closure의 마디다. PrepareLayeredSlab 뒤에 부른다. specularTransmission은 정반사가 남긴 빛,
// fuzzTransmission은 fuzz가 남긴 빛의 비율이다(시선 방향 에너지 표).
LayeredNode LayeredSlabNode(LayeredSlab slab, float coverage, float NoV, float specularTransmission,
                            float fuzzTransmission) {
    LayeredNode node;
    node.coverage = coverage;
    node.throughput = float3(0.0, 0.0, 0.0);
    node.transmittance = float3(0.0, 0.0, 0.0);
    if (LayeredScatterKind(slab.state) == LayeredScatterSimpleVolume) {
        const float3 meanFreePath = slab.meanFreePath * LayeredCentimeterToMeter;
        const float blend = LayeredVolumeBlend(meanFreePath);
        const float viewNoV = LayeredRefractedNoV(slab.f0.y, NoV);
        node.throughput = LayeredVolumeTransmittance(meanFreePath, viewNoV) * (specularTransmission * blend);
        node.transmittance = LayeredVolumeTransmittance(meanFreePath, 1.0) * blend;
    }

    node.throughput *= fuzzTransmission;
    // 단순 clear coat의 둘째 거칠기는 이 층의 아래 lobe라 퍼짐에 넣지 않는다.
    const bool haze = HasLayeredState(slab.state, LayeredStateHaze) && !slab.simpleClearCoat;
    const float roughness = haze ? lerp(slab.roughness, slab.hazeRoughness, slab.hazeWeight) : slab.roughness;
    node.variance = LobeRoughnessToVariance(roughness) * coverage;
    node.thickness = max(slab.thickness, 0.0);
    node.topCoverage = coverage;
    node.topRoughness = roughness;
    return node;
}

// 맨 아래 closure의 마디다. 그 아래에 층이 없으므로 거친 굴절의 겉층이 아니다.
LayeredNode BottomNode(LayeredNode slab) {
    LayeredNode node = slab;
    node.thickness = 0.0;
    node.topCoverage = 0.0;
    node.topRoughness = 0.0;
    return node;
}

LayeredNode WeightNode(LayeredNode child, float weight) {
    LayeredNode node = child;
    node.coverage *= saturate(weight);
    node.variance *= saturate(weight);
    node.thickness *= saturate(weight);
    node.topCoverage *= saturate(weight);
    return node;
}

// 위아래 층의 coverage는 서로 무관하다고 본다: 둘 다, 위만, 아래만 덮는 비율로 섞는다. 결과는 덮인
// 부분의 값이 되도록 전체 coverage로 나눈다(UE는 나누지 않아 겹친 세로 층이 어두워진다 — LSD11).
float3 CombineLayeredTransmittance(float topCoverage, float3 top, float bottomCoverage, float3 bottom) {
    const float both = topCoverage * bottomCoverage;
    const float onlyTop = topCoverage * (1.0 - bottomCoverage);
    const float onlyBottom = bottomCoverage * (1.0 - topCoverage);
    const float covered = max(both + onlyTop + onlyBottom, LayeredEpsilon);
    return saturate((top * onlyTop + bottom * onlyBottom + top * bottom * both) / covered);
}

float CombineLayeredCoverage(float topCoverage, float bottomCoverage) {
    return topCoverage + bottomCoverage * (1.0 - topCoverage);
}

LayeredNode VerticalNode(LayeredNode top, LayeredNode bottom) {
    LayeredNode node;
    node.coverage = CombineLayeredCoverage(top.coverage, bottom.coverage);
    node.throughput = CombineLayeredTransmittance(top.coverage, top.throughput, bottom.coverage, bottom.throughput);
    node.transmittance =
        CombineLayeredTransmittance(top.coverage, top.transmittance, bottom.coverage, bottom.transmittance);
    node.variance = top.variance + bottom.variance;
    node.thickness = top.thickness + bottom.thickness;
    node.topCoverage = top.topCoverage;
    node.topRoughness = top.topRoughness;
    return node;
}

// a와 b 가운데 b가 mix만큼 차지한다. coverage가 큰 쪽이 투과를 더 정한다.
LayeredNode HorizontalNode(LayeredNode a, LayeredNode b, float mix) {
    const float shareB = saturate(mix);
    const float shareA = 1.0 - shareB;
    LayeredNode node;
    node.coverage = shareA * a.coverage + shareB * b.coverage;
    const float3 throughput = a.throughput * (shareA * a.coverage) + b.throughput * (shareB * b.coverage);
    const float3 transmittance = a.transmittance * (shareA * a.coverage) + b.transmittance * (shareB * b.coverage);
    node.throughput = throughput / max(node.coverage, LayeredEpsilon);
    node.transmittance = transmittance / max(node.coverage, LayeredEpsilon);
    node.variance = lerp(a.variance, b.variance, shareB);
    node.thickness = lerp(a.thickness, b.thickness, shareB);
    node.topCoverage = lerp(a.topCoverage, b.topCoverage, shareB);
    node.topRoughness = lerp(a.topRoughness, b.topRoughness, shareB);
    return node;
}

LayeredNode AddNode(LayeredNode a, LayeredNode b) {
    const float shareA = saturate(a.coverage) / max(saturate(a.coverage) + saturate(b.coverage), LayeredEpsilon);
    LayeredNode node;
    node.coverage = saturate(a.coverage + b.coverage);
    node.throughput = lerp(b.throughput, a.throughput, shareA);
    node.transmittance = lerp(b.transmittance, a.transmittance, shareA);
    node.variance = lerp(a.variance, b.variance, 0.5);
    node.thickness = lerp(a.thickness, b.thickness, 0.5);
    node.topCoverage = lerp(a.topCoverage, b.topCoverage, 0.5);
    node.topRoughness = lerp(a.topRoughness, b.topRoughness, 0.5);
    return node;
}

// coverage는 parameter blending으로 접힌 closure가 남긴 값이다(접지 않았으면 1).
LayeredPlacement BeginLayeredPlacement(float coverage, float roughness) {
    LayeredPlacement placement;
    placement.weight = float3(coverage, coverage, coverage);
    placement.coverage = coverage;
    placement.transmittanceAbove = float3(1.0, 1.0, 1.0);
    placement.coverageAbove = 0.0;
    placement.topWeight = coverage;
    placement.roughness = roughness;
    return placement;
}

// 무게 연산과 가로 섞기의 몫이다.
void PlaceWeight(inout LayeredPlacement placement, float weight) {
    const float share = saturate(weight);
    placement.weight *= share;
    placement.coverage *= share;
    placement.topWeight *= share;
}

// closure가 세로 층의 아래쪽에 있을 때 위쪽 마디의 영향을 더한다. trackRoughness면 위층이 빛을 퍼뜨린
// 만큼 이 closure의 정반사도 넓어진다.
void PlaceBelow(inout LayeredPlacement placement, LayeredNode top, bool trackRoughness) {
    const float covered = saturate(top.coverage);
    placement.weight *= (1.0 - covered) + top.throughput * covered;
    placement.transmittanceAbove = CombineLayeredTransmittance(covered, top.transmittance, placement.coverageAbove,
                                                               placement.transmittanceAbove);
    placement.coverageAbove = CombineLayeredCoverage(covered, placement.coverageAbove);
    placement.topWeight *= 1.0 - covered;
    if (trackRoughness) {
        const float passed = covered * dot(top.transmittance, float3(1.0, 1.0, 1.0) / 3.0);
        const float variance = LobeRoughnessToVariance(placement.roughness) + top.variance * passed;
        placement.roughness = LobeVarianceToRoughness(variance);
    }
}
