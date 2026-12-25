// 전역 거리장의 위치에서 객체 표면까지의 거리다(Docs/Design/Renderer 37.5c절 3.3). DistanceFieldSceneCommon.rsh의
// 자원 넷과 GlobalDistanceFieldUpdateRoot를 먼저 선언해야 한다.
#pragma once

#include "/Engine/Private/DistanceField/DistanceFieldSceneCommon.rsh"
#include "/Engine/Private/DistanceField/GlobalDistanceFieldUpdate.rsh"

// 상대 위치에서 객체 표면까지의 거리(cm)다. maxDistance 이상이면 maxDistance다.
float GlobalFieldDistanceToObject(uint index, float3 position, float maxDistance) {
    const DistanceFieldObject object = LoadDistanceFieldObject(index);
    const float3 relative =
        DistanceFieldRelativePosition(object, GlobalDistanceFieldUpdateRoot.clipmapCenterHigh.xyz,
                                      GlobalDistanceFieldUpdateRoot.clipmapCenterLow.xyz + position);
    return DistanceToObjectSurface(object, relative, maxDistance);
}
