// 장면 깊이(device Z)의 화면 기울기다(Docs/Design/Renderer 34.2절, 53.7절). decal의 면 법선과 contact shadow의
// 시작 면이 같이 쓴다. 화면에서 평면의 device Z는 원근과 직교 모두 선형이라, 평면에서는 이 기울기가 정확하다.
//
// View 상수(viewRectMin, renderSize)를 include하기 전에 둔다.
#pragma once

// 한 축(axis = (1, 0)이나 (0, 1))으로 앞 texel에서 가운데까지(x), 가운데에서 뒤 texel까지(y)의 device Z 차이다.
// view 사각형 밖의 이웃은 쓰지 않고(화면을 나눈 다른 view의 깊이다) 반대쪽 차이를 대신 준다. 두 이웃이 모두
// 밖이면 0이다.
float2 DeviceDepthDeltas(Texture2D<float> depth, int2 texel, int2 axis, float centerZ) {
    const int2 rectMin = int2(viewRectMin);
    const int2 rectMax = rectMin + int2(renderSize);
    const int2 before = texel - axis;
    const int2 after = texel + axis;
    const bool hasBefore = all(before >= rectMin);
    const bool hasAfter = all(after < rectMax);
    const float beforeDelta = hasBefore ? centerZ - depth.Load(int3(max(before, rectMin), 0)) : 0.0;
    const float afterDelta = hasAfter ? depth.Load(int3(min(after, rectMax - 1), 0)) - centerZ : 0.0;
    return float2(hasBefore ? beforeDelta : afterDelta, hasAfter ? afterDelta : beforeDelta);
}

// 한 축으로 한 texel 갈 때의 device Z 차이다. 두 이웃 가운데 가운데와 가까운 쪽을 쓴다(다른 면에 걸친 이웃을
// 피한다).
float DeviceDepthSlope(Texture2D<float> depth, int2 texel, int2 axis, float centerZ) {
    const float2 deltas = DeviceDepthDeltas(depth, texel, axis, centerZ);
    return abs(deltas.y) < abs(deltas.x) ? deltas.y : deltas.x;
}
