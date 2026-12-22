// Petzval 렌즈의 소용돌이 bokeh 변환이다(Docs/Design/Renderer 51.5.10절 PP2e — UE DOFGatherKernel.ush 커널 변환,
// DOFHybridScatterVertexShader.usf CalcPetzvalTransform). gather는 표본 자리에, 흩뿌리기는 점에서 픽셀까지의 자리에 건다.
// CPU 짝은 Sandbox DepthOfFieldGatherReference의 PetzvalReference다.
#pragma once

// 흐림 가운데 place(화면 가운데가 0, 끝이 ±1, y는 아래)의 대칭 행렬 (xx, xy, yy)다. petzval = (세기, 감쇠 지수, 제외
// 사각형 반 크기 x·y)이고 boxRadius는 그 모서리 반경이다. 세기가 양수면 화면 가운데를 보는 방향, 음수면 그에 수직인
// 방향의 거리를 늘린다(흐림 모양은 그만큼 좁아진다). inverse면 역행렬이다.
float3 DepthOfFieldPetzval(float2 place, float4 petzval, float boxRadius, bool inverse) {
    const float2 outside = sign(place) * max(abs(place) - petzval.zw + boxRadius, 0.0);
    const float reach = length(outside);
    const float beyond = max(reach - boxRadius, 0.0);
    float3 axes = float3(1.0, 0.0, 1.0);
    if (petzval.x != 0.0 && beyond > 0.0) {
        const float2 normal = outside / reach;
        const float2 axis = petzval.x > 0.0 ? normal : float2(normal.y, -normal.x);
        const float stretch = 1.0 + abs(petzval.x) * pow(max(beyond, 1.0e-6), petzval.y);
        const float scale = inverse ? 1.0 / stretch : stretch;
        axes += (scale - 1.0) * float3(axis.x * axis.x, axis.x * axis.y, axis.y * axis.y);
    }

    return axes;
}

// 대칭 행렬 (xx, xy, yy)를 자리에 곱한다.
float2 DepthOfFieldTransform(float3 axes, float2 offset) {
    return float2(dot(axes.xy, offset), dot(axes.yz, offset));
}
