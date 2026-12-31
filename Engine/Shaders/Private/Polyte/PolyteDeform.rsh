// 휘는 메시(스플라인 메시)의 Polyte 정점을 제자리로 옮긴다(Docs/Design/Renderer 56.10.4절). page에서 위치를 읽는
// 셰이더는 모두 이 함수를 거친다. 그래야 이웃 cluster의 같은 정점이 같은 자리에 놓인다. 머티리얼 pass는 정점 입력이
// 휜다(StaticMeshVertexFetch.rsh). polyteScene과 polyteInstanceCustomData를 선언하는 파라미터 묶음을 먼저 include한다.
//
// 사용 예:
//   const PolyteDeform deform = LoadPolyteDeform(draw.row, false);
//   precise const float3 local = DeformPolytePosition(deform, LoadPolytePosition(polytePages, cluster, vertex_));
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Private/Scene/GpuSceneRowLink.rsh"
#include "/Engine/Shared/GpuSceneLayout.h"

// 머티리얼 pass는 정점 입력이 같은 버퍼로 이미 정의했다(SplineMeshDeform.rsh).
#if !defined(SPLINE_MESH_ROW)
#define SPLINE_MESH_ROW(index) polyteInstanceCustomData[index]
#endif
#include "/Engine/Private/VertexInput/SplineMeshFormula.rsh"

struct PolyteDeform {
    // 거짓이면 휘지 않는 메시이고 spline은 0이다.
    bool bends;
    SplineMeshValues spline;
};

// GPU Scene 행이 가리키는 스플라인 메시 값의 첫 원소 + 1이다. 0이면 휘지 않는다.
uint PolyteSplineLink(uint row) {
    return GpuSceneSplineLink(polyteScene[row * GpuSceneInstanceFloat4Count + GpuSceneBoundsExtentFloat4].w);
}

// previous면 이전 프레임의 값이다.
PolyteDeform LoadPolyteDeform(uint row, bool previous) {
    const uint link = PolyteSplineLink(row);
    PolyteDeform deform = (PolyteDeform)0;
    deform.bends = link != 0u;
    if (deform.bends) {
        deform.spline = LoadSplineMeshValues(link, previous);
    }

    return deform;
}

float3 DeformPolytePosition(PolyteDeform deform, float3 local) {
    precise float3 result = local;
    if (deform.bends) {
        result = SplineMeshDeformPoint(deform.spline, local);
    }

    return result;
}

// 앞면이 도는 방향이 반대인가다: 음수 배율, 거울상으로 시작하는 곡선, 거울상으로 놓은 부품(PolyteAttachmentIsMirrored)
// 가운데 참인 것이 홀수일 때다(56.5절, Docs/Design/Polyte 11.5.3절).
bool PolyteIsFlipped(uint row, PolyteDeform deform, bool attachedMirrored) {
    const uint flags = (uint)polyteScene[row * GpuSceneInstanceFloat4Count + GpuSceneCurrentPositionFloat4].w;
    const bool negative = (flags & GpuSceneInstanceFlagNegativeDeterminant) != 0u;
    const bool mirrored = deform.bends && SplineMeshFacingSign(deform.spline) < 0.0;
    return (negative != mirrored) != attachedMirrored;
}
