// 물체 하나의 custom primitive data를 GPU Scene 행이 가리키는 구간에서 읽는다(Docs/Design/Renderer 58.3·58.5절).
// 구간은 지금 값 e개와 이전 프레임 값 e개의 float4다. 장면 버퍼 sceneResources_instanceCustomData를 읽는다.
//
// 사용 예:
//   const GpuSceneInstance instance = LoadGpuSceneInstance(row);
//   const float4 first = CustomPrimitiveDataElement(instance, 0u, false);   // 값 0–3
#pragma once

#include "/Engine/Private/Scene/GpuSceneRead.rsh"

// 값 element × 4부터 넷이다. 물체가 그만큼 쓰지 않았으면 0이다. previous면 이전 프레임의 값이다.
float4 CustomPrimitiveDataElement(GpuSceneInstance instance, uint element, bool previous) {
    float4 value = float4(0.0, 0.0, 0.0, 0.0);
    if (element < instance.customDataElements) {
        const uint first = instance.customData - 1u + (previous ? instance.customDataElements : 0u);
        value = sceneResources_instanceCustomData[first + element];
    }

    return value;
}
