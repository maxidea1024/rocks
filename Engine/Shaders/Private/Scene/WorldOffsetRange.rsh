// WPO(정점을 옮기는 머티리얼)를 끄는 거리와 그림자 맵의 범위를 견준다(Docs/Design/VirtualShadows 9.7절). 물체를 층에
// 나누는 culling과 정점 셰이더가 같은 함수를 써야 정적 층에 흔들리는 모양이 남지 않는다. 바인딩을 읽지 않는다.
//
// 사용 예:
//   const float range = LoadVirtualShadowMapFloat(map, VirtualShadowMapWorldOffsetRange);
//   const bool still = WorldOffsetStopsInRange(instance.worldOffsetDisableDistanceSquared, range);
#pragma once

// disableDistanceSquared는 끄는 거리의 제곱(cm², 0이면 끄지 않는다), rangeSquared는 맵 자료의
// VirtualShadowMapWorldOffsetRange(cm², 0이면 맵으로 정하지 않는다)다.
bool WorldOffsetStopsInRange(float disableDistanceSquared, float rangeSquared) {
    return disableDistanceSquared > 0.0 && disableDistanceSquared < rangeSquared;
}
