// lens flare 두 pass가 같이 쓰는 식이다(Docs/Design/Renderer 51.7.4절 PP4b — UE PostProcessLensFlares.usf).
#pragma once

// 화면 좌표([−1, 1])의 부드러운 원이다. 가운데가 1, 반지름 1 밖이 0이다.
float LensDiscMask(float2 position) {
    const float inside = saturate(1.0 - dot(position, position));
    return inside * inside;
}
