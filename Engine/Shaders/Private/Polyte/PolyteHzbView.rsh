// view 표와 GPU Scene 항목을 HZB 시험(Scene/HzbOcclusion.rsh)의 카메라와 물체로 읽는다(Docs/Design/Polyte 5.2절, 배치는
// Shared/PolyteCullLayout.h). polyteViews와 polyteScene을 선언하는 파라미터 묶음을 먼저 include한다.
#pragma once

#include "/Engine/Private/Scene/HzbOcclusion.rsh"
#include "/Engine/Shared/GpuSceneLayout.h"
#include "/Engine/Shared/PolyteCullLayout.h"

// flags는 PolyteViewForward의 w다. previous면 이전 프레임의 카메라와 HZB 크기다.
HzbCamera LoadPolyteCamera(uint view, uint flags, bool previous) {
    const uint base = view * PolyteViewFloat4Count;
    const uint clip = base + (previous ? PolyteViewPreviousClip : PolyteViewClip);
    const float4 sizes = polyteViews[base + (previous ? PolyteViewPreviousSizes : PolyteViewSizes)];
    const float4 projection = polyteViews[base + PolyteViewProjection];
    const float4 mips = polyteViews[base + PolyteViewMips];
    HzbCamera camera;
    camera.translatedToClip =
        float4x4(polyteViews[clip], polyteViews[clip + 1u], polyteViews[clip + 2u], polyteViews[clip + 3u]);
    camera.positionHigh = polyteViews[base + (previous ? PolyteViewPreviousCameraHigh : PolyteViewCameraHigh)].xyz;
    camera.positionLow = polyteViews[base + (previous ? PolyteViewPreviousCameraLow : PolyteViewCameraLow)].xyz;
    camera.projection = previous ? projection.zw : projection.xy;
    camera.ortho = (flags & PolyteViewOrtho) != 0u;
    camera.nearClip = (flags & PolyteViewNoNearClip) == 0u;
    camera.viewSize = int2(sizes.xy);
    camera.hzbSize = int2(sizes.zw);
    camera.hzbMips = (uint)(previous ? mips.y : mips.x);
    return camera;
}

// previous면 이전 프레임의 변환이다.
HzbObject LoadPolyteObject(uint row, bool previous) {
    const uint base = row * GpuSceneInstanceFloat4Count;
    const uint columns = base + (previous ? GpuScenePreviousMatrixFloat4 : GpuSceneCurrentMatrixFloat4);
    HzbObject object;
    object.positionHigh =
        polyteScene[base + (previous ? GpuScenePreviousPositionFloat4 : GpuSceneCurrentPositionFloat4)].xyz;
    object.column0 = polyteScene[columns];
    object.column1 = polyteScene[columns + 1u];
    object.column2 = polyteScene[columns + 2u];
    return object;
}
