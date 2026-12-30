// 인스턴스마다의 그리기 거리 판정이다(Docs/Design/Renderer 55.5절). 정점 셰이더와 HZB 판정이 같은 함수를 쓴다. 바인딩을
// 읽지 않는다.
//
// limits는 묶음 값 float4 0(InstanceGroupDistanceFloat4)이다: z 최소 거리의 제곱, w 끝 거리의 제곱(cm², 0이면 없음).
// 거리 배율은 이미 곱해져 있다. 묶음이 아닌 인스턴스는 0을 넘긴다.
#pragma once

// 그리지 않는 인스턴스의 모든 정점이 가는 점이다. clip 공간 밖이라 삼각형이 통째로 사라진다.
static const float4 InstanceHiddenClipPosition = float4(2.0, 2.0, 2.0, 1.0);

// 거리 제한이 있는가다.
bool InstanceHasDrawDistance(float4 limits) {
    return limits.z > 0.0 || limits.w > 0.0;
}

// distanceSquared(cm²)는 카메라에서 인스턴스 bounds 중심까지다.
bool InstanceInDrawDistance(float4 limits, float distanceSquared) {
    return (limits.z <= 0.0 || distanceSquared >= limits.z) && (limits.w <= 0.0 || distanceSquared <= limits.w);
}
