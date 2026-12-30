// ACES 출력 변환 LUT 둘이 같이 쓰는 입출력이다(Docs/Design/Renderer 51.8.4절 PP5a). AcesOutputLutParameters·
// AcesOutputLutConstants 뒤에 include한다.
#pragma once

#include "/Engine/Private/Color/LutCoordinates.rsh"
#include "/Engine/Private/PostProcess/Color/ColorLutValues.rsh"

float4 AcesLutValue(int index) {
    return acesLutValues.Load(int3(index, 0, 0));
}

// 줄 셋을 행렬로 묶는다. mul(행렬, 색)으로 쓴다.
float3x3 AcesLutMatrix(int first) {
    return float3x3(AcesLutValue(first).xyz, AcesLutValue(first + 1).xyz, AcesLutValue(first + 2).xyz);
}

// 칸의 장면 색(선형 AP1)이다.
float3 AcesLutInput(uint3 texel) {
    return PqToLinear(LutTexelToNeutralColor(texel, float(AcesOutputLutRoot.acesLutOptions.x))) / 100.0;
}

// 화면 색(nit)의 신호다.
float3 AcesLutSignal(float3 nits) {
    float3 signal = float3(0.0, 0.0, 0.0);
    if (AcesOutputLutRoot.acesLutOptions.y != 0) {
        signal = LinearToPq(max(nits, 0.0));
    } else {
        signal = LinearToSrgb(saturate(nits / 100.0));
    }

    return signal;
}
