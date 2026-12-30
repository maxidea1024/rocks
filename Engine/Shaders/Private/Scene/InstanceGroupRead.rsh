// 인스턴스 묶음 값과 custom data 읽기다(Docs/Design/Renderer 55.4절). 묶음을 받는 정점 입력(정적 메시, Polyte)만
// include한다. 묶음 버퍼 둘(sceneResources_instanceGroups·instanceCustomData)을 읽는다.
//
// 사용 예:
//   const float4 limits = InstanceGroupDrawLimits(instance);
//   const GpuSceneInstance object = InstanceGroupObject(instance);
#pragma once

#include "/Engine/Private/Scene/GpuSceneRead.rsh"
#include "/Engine/Shared/InstanceGroupLayout.h"

static const uint InstanceCustomFloatsPerElement = 4u;

// 묶음 값의 float4 하나다. group은 GpuSceneInstance::group이고 0이 아니어야 한다.
float4 InstanceGroupValue(uint group, uint element) {
    return sceneResources_instanceGroups[(group - 1u) * InstanceGroupFloat4Count + element];
}

// 그리기 거리와 fade 값이다. 묶음이 아니면 0이다(제한 없음).
float4 InstanceGroupDrawLimits(GpuSceneInstance instance) {
    float4 limits = float4(0.0, 0.0, 0.0, 0.0);
    if (instance.group != 0u) {
        limits = InstanceGroupValue(instance.group, InstanceGroupDistanceFloat4);
    }

    return limits;
}

// 묶음 전체를 primitive 하나로 본 항목이다: 모든 인스턴스를 감싼 상자와 primitive 행렬이다. 위치 상위, actor 위치,
// 플래그는 인스턴스의 것 그대로다(플래그의 부호 bit는 인스턴스의 부호다). 묶음이 아니면 instance다.
GpuSceneInstance InstanceGroupObject(GpuSceneInstance instance) {
    GpuSceneInstance object = instance;
    if (instance.group != 0u) {
        const float4 boundsCenter = InstanceGroupValue(instance.group, InstanceGroupBoundsCenterFloat4);
        object.localBoundsCenter = boundsCenter.xyz;
        object.localSphereRadius = boundsCenter.w;
        object.localBoundsExtent = InstanceGroupValue(instance.group, InstanceGroupBoundsExtentFloat4).xyz;
        object.localToRelative0 = InstanceGroupValue(instance.group, InstanceGroupMatrixFloat4);
        object.localToRelative1 = InstanceGroupValue(instance.group, InstanceGroupMatrixFloat4 + 1u);
        object.localToRelative2 = InstanceGroupValue(instance.group, InstanceGroupMatrixFloat4 + 2u);
        object.previousPositionHigh = InstanceGroupValue(instance.group, InstanceGroupPreviousPositionFloat4).xyz;
        object.previousLocalToRelative0 = InstanceGroupValue(instance.group, InstanceGroupPreviousMatrixFloat4);
        object.previousLocalToRelative1 = InstanceGroupValue(instance.group, InstanceGroupPreviousMatrixFloat4 + 1u);
        object.previousLocalToRelative2 = InstanceGroupValue(instance.group, InstanceGroupPreviousMatrixFloat4 + 2u);
    }

    return object;
}

// 거리에 따라 1에서 0으로 주는 값이다(UE PerInstanceParams.x — LocalVertexFactory.ush:914–925). 묶음이 아니면 1이다.
float InstanceGroupFade(GpuSceneInstance instance) {
    const float4 limits = InstanceGroupDrawLimits(instance);
    const float3 center = GpuSceneTranslatedWorldPosition(instance, instance.localBoundsCenter);
    return 1.0 - saturate((length(center) - limits.x) * limits.y);
}

// 인스턴스의 custom float 하나다. row는 그 인스턴스의 GPU Scene 행이다. 묶음이 아니거나 index가 범위 밖이면
// defaultValue다(UE GetPerInstanceCustomData).
float InstanceGroupCustomData(GpuSceneInstance instance, uint row, uint index, float defaultValue) {
    float value = defaultValue;
    if (instance.group != 0u) {
        // 첫 GPU 행, custom data의 첫 원소, custom float 수다.
        const float4 rows = InstanceGroupValue(instance.group, InstanceGroupRowsFloat4);
        const uint count = (uint)rows.z;
        if (index < count) {
            const uint elements = (count + InstanceCustomFloatsPerElement - 1u) / InstanceCustomFloatsPerElement;
            const uint first = (uint)rows.y + (row - (uint)rows.x) * elements;
            const float4 packed = sceneResources_instanceCustomData[first + index / InstanceCustomFloatsPerElement];
            value = packed[index % InstanceCustomFloatsPerElement];
        }
    }

    return value;
}
