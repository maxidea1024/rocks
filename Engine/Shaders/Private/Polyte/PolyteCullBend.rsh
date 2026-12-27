// 휘는 메시의 LOD 구와 상자를 휜 메시의 것으로 바꾼다(Docs/Design/Renderer 56.10.2·56.10.3절).
#pragma once

#include "/Engine/Private/Polyte/PolyteDeform.rsh"

// 상자를 감쌀 때 놓는 단면 수다(UE SplineMeshDeformLocalBounds).
static const uint PolyteBoxSlices = 8u;

struct PolyteCullBend {
    PolyteDeform deform;
    // 메시 안의 두 점 사이 거리가 늘어나는 배율의 상한이다.
    float maxStretch;
    // 메시 오차를 화면에 옮기는 배율이다.
    float errorScale;
    // 자리를 곡선 비율로 두 번 미분한 값의 상한(cm)이다.
    float bulge;
    float boundsScale;
};

// 휘지 않는 메시의 값이다.
PolyteCullBend NoPolyteCullBend() {
    PolyteCullBend bend;
    bend.deform = (PolyteDeform)0;
    bend.maxStretch = 1.0;
    bend.errorScale = 1.0;
    bend.bulge = 0.0;
    bend.boundsScale = 1.0;
    return bend;
}

// previous면 이전 프레임의 값이다.
PolyteCullBend LoadPolyteCullBend(uint row, bool previous) {
    PolyteCullBend bend = NoPolyteCullBend();
    const uint link = PolyteSplineLink(row);
    if (link != 0u) {
        const uint first = SplineMeshFirstRow(link, previous);
        const float4 values = polyteInstanceCustomData[first + SplineMeshPolyteFloat4];
        bend.deform.bends = true;
        bend.deform.spline = LoadSplineMeshValues(link, previous);
        bend.maxStretch = values.x;
        bend.errorScale = values.y;
        bend.bulge = values.z;
        bend.boundsScale = polyteInstanceCustomData[first + SplineMeshRatioFloat4].z;
    }

    return bend;
}

// 부모의 구가 자식의 구를 감싸면 옮긴 구도 그렇다: 중심 사이의 거리와 반지름이 같은 배율 안에서 늘어난다. 노드와
// cluster가 같은 구에 같은 값을 얻어야 하므로 precise다.
float4 BendPolyteSphere(PolyteCullBend bend, float4 sphere) {
    precise float4 result = sphere;
    if (bend.deform.bends) {
        result = float4(SplineMeshDeformPoint(bend.deform.spline, sphere.xyz), sphere.w * bend.maxStretch);
    }

    return result;
}

// 진행 축으로 고르게 놓은 단면들을 감싸고, 단면 사이로 부푸는 만큼 넓힌다.
void BendPolyteBox(PolyteCullBend bend, inout float3 center, inout float3 extent) {
    if (bend.deform.bends) {
        const SplineMeshValues spline = bend.deform.spline;
        const float3 along =
            float3(spline.axis == 0u ? 1.0 : 0.0, spline.axis == 1u ? 1.0 : 0.0, spline.axis == 2u ? 1.0 : 0.0);
        const float spacing = 2.0 * dot(extent, along) / float(PolyteBoxSlices - 1u);
        const float begin = dot(center - extent, along);
        const float3 sectionCenter = center * (1.0 - along);
        const float3 sectionExtent = extent * (1.0 - along);
        float3 lowest = 1.0e30.xxx;
        float3 highest = -1.0e30.xxx;
        [loop]
        for (uint index = 0u; index < PolyteBoxSlices; ++index) {
            const SplineMeshSlice slice =
                SplineMeshSliceAt(spline, SplineMeshRatio(spline, begin + spacing * float(index)));
            const float3 placed = slice.origin + mul(sectionCenter * slice.scale, slice.axes);
            const float3 reach = mul(sectionExtent * abs(slice.scale), abs(slice.axes));
            lowest = min(lowest, placed - reach);
            highest = max(highest, placed + reach);
        }

        // 단면 사이의 점은 이웃한 두 단면을 이은 선분에서 이만큼, 가까운 단면에서 배율만큼보다 멀지 않다. 1/32은
        // 2차 미분을 잰 표본이 놓칠 수 있는 꺾임의 몫이다(56.10.3절).
        const float range = abs(spline.endTangent.w);
        const float ratioStep = range == 0.0 ? 0.0 : spacing / range;
        const float padding = min(bend.bulge * ratioStep * ratioStep * 0.125 + bend.maxStretch * spacing / 32.0,
                                  bend.maxStretch * spacing * 0.5);
        center = (lowest + highest) * 0.5;
        extent = ((highest - lowest) * 0.5 + padding) * bend.boundsScale;
    }
}
