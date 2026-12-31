// Polyte 정점 입력이 voxel의 픽셀 하나에서 정점 값을 만드는 함수다(Docs/Design/Polyte 10.7절). 삼각형처럼 보간하지 않고 맞은
// voxel의 정점 하나를 읽는다. 위치는 깊이로 되돌린 자리이고, 법선은 그 voxel에서 보이는 법선 가운데 하나를 픽셀과
// 프레임마다 고른다. WPO와 변위는 더하지 않는다: 래스터가 brick을 멈춘 채로 그렸다.
//
// MATERIAL_ANALYTIC_DERIVATIVES가 1인 pass에서 MeshPassPolyteTriangle.rsh와 polyteBlueNoise를 선언하는 파라미터 묶음 뒤에
// include한다. MESH_PASS_POLYTE_VOXEL_MEAN_NORMAL이 1이면 법선을 고르지 않고 보이는 법선의 평균 방향을 주며
// polyteBlueNoise가 없어도 된다(프레임을 섞지 않는 Radia 카드).
#pragma once

#ifndef MESH_PASS_POLYTE_VOXEL_MEAN_NORMAL
#define MESH_PASS_POLYTE_VOXEL_MEAN_NORMAL 0
#endif

// voxel의 함수는 장면 버퍼를 엔진 셰이더의 이름으로 읽는다.
#define polyteScene sceneResources_instanceData
#define polyteInstanceCustomData sceneResources_instanceCustomData

#include "/Engine/Private/BasePass/MeshPassPolyteCorners.rsh"
#include "/Engine/Private/Common/SceneDepthPosition.rsh"
#include "/Engine/Private/Math/SampleWarping.rsh"
#include "/Engine/Private/Math/ScreenNoise.rsh"
#include "/Engine/Private/Math/VectorMath.rsh"
#include "/Engine/Private/Polyte/PolyteVoxelSurface.rsh"

// UV 밀도를 모르는 채널에서 UV 1이 덮는 길이(cm)와, 이웃 픽셀로 UV가 옮겨 가는 거리의 상한이다.
static const float MeshPassVoxelUvDensity = 20.0;
static const float MeshPassVoxelMaxUvShift = 0.125;
// 이웃 픽셀의 위치를 옮기는 직교 축 둘이다. 어느 좌표 평면으로 투영해도 둘이 한 줄로 겹치지 않는다. 보는 방향에 수직인 축은
// 옆에서 볼 때 XY로 투영한 텍스처의 기울기 하나가 0에 가까워 mip이 지나치게 날카롭다.
static const float3 MeshPassVoxelAxisX = float3(0.57735027, 0.57735027, 0.57735027);
static const float3 MeshPassVoxelAxisY = float3(0.70710678, -0.70710678, 0.0);

// 이웃 자리를 만드는 값이다.
struct MeshPassPolyteVoxelStep {
    // UV 채널 0부터 3까지와, 그 뒤의 채널이 옮겨 가는 거리다.
    float4 uv;
    float otherUv;
    // 픽셀 하나가 덮는 길이(cm)다.
    float distance;
};

// 잡음을 고르는 프레임이다. 프레임을 섞지 않는 view는 잡음이 멈추게 0이다(C++ MakePolyteCullView와 같은 규칙).
uint MeshPassPolyteNoiseFrame() {
    return temporalAaParams.y > 1.0 ? stateFrameIndex % PolyteNoiseFrameCount : 0u;
}

// 보이는 법선이다. axis는 분포의 축(world), pixel은 SV_Position의 xy다.
float3 MeshPassPolyteVoxelNormal(PolyteVoxelCluster voxels, uint voxel, float3 axis, float3 toViewer, float2 pixel) {
    float3 normal = dot(axis, toViewer) < 0.0 ? -axis : axis;
    if (voxels.hasRoughness) {
        const float roughness = LoadPolyteVoxelRoughness(polytePages, voxels, voxel);
        // 완전한 평면의 0은 나눌 수 없으므로 조금 띄운다.
        const float3 spread =
            roughness <= 1.0 ? float3(max(roughness, 1.0e-3).xx, 1.0) : float3(1.0, 1.0, 1.0 / roughness);
        float3 tangent;
        float3 bitangent;
        BuildOrthonormalBasis(axis, tangent, bitangent);
        const float3 view = float3(dot(toViewer, tangent), dot(toViewer, bitangent), dot(toViewer, axis));
#if MESH_PASS_POLYTE_VOXEL_MEAN_NORMAL
        // 보이는 법선의 평균 방향이다.
        const float3 local = normalize(view * spread * spread);
#else
        const uint2 viewPixel = uint2(pixel - viewRectMin);
        const uint frame = MeshPassPolyteNoiseFrame();
        const float2 random = float2(BlueNoiseScalar(polyteBlueNoise, viewPixel, frame),
                                     BlueNoiseScalar(polyteBlueNoise, viewPixel + uint2(64u, 64u), frame));
        const float3 local = SampleSggxVisibleNormal(view, spread, random);
#endif
        normal = normalize(tangent * local.x + bitangent * local.y + axis * local.z);
    }

    return normal;
}

// voxel 하나를 정점 버퍼에서 읽은 것처럼 준다. unplaced는 본이나 붙임으로 옮기기 전의 위치다. 곡선은 정점 입력이 휜다.
VertexInputAttributes LoadMeshPassPolyteVoxel(PolyteDrawCluster draw, PolyteCluster cluster,
                                              PolyteVoxelCluster voxels, uint brickIndex, uint voxel,
                                              float3 unplaced) {
    const PolyteVertexFrame frame = LoadPolyteVertexFrame(polytePages, voxels.attributes, voxel);
    const PolytePose pose =
        LoadPolytePose(sceneResources_instanceData, sceneResources_skinData, polyteAttachments, draw.row,
                       draw.attachment, cluster, false);
    const PolytePose previousPose =
        LoadPolytePose(sceneResources_instanceData, sceneResources_skinData, polyteAttachments, draw.row,
                       draw.attachment, cluster, true);
    VertexInputAttributes input;
    input.position = unplaced;
    input.previousPosition = unplaced;
    float3 normal = frame.normal;
    if (PolytePoseMoves(pose)) {
        const PolyteSkinMatrix bone =
            LoadPolytePoseMatrix(polytePages, sceneResources_skinData, cluster, brickIndex, pose);
        input.position = PolyteSkinPosition(bone, unplaced);
        input.previousPosition =
            PolyteSkinPosition(LoadPolytePoseMatrix(polytePages, sceneResources_skinData, cluster, brickIndex,
                                                    previousPose),
                               unplaced);
        normal = PolytePoseNormal(pose, bone, normal);
    }

    input.tangent = float4(PolytePerpendicular(normal), 1.0);
    input.normal = float4(normal, 1.0);
    input.color = frame.color;
    LoadMeshPassPolyteTexCoords(input, voxels.attributes, voxel, draw.row);
    return input;
}

MeshPassPolyteVoxelStep MeshPassPolyteVoxelStepOf(float4 densities, GpuSceneInstance instance, float viewDepth) {
    const float3x3 toWorld = GpuSceneLocalToWorldLinear(instance);
    const float scale =
        sqrt(max(dot(toWorld[0], toWorld[0]), max(dot(toWorld[1], toWorld[1]), dot(toWorld[2], toWorld[2]))));
    const float3 up = float3(translatedWorldToClip[0].y, translatedWorldToClip[1].y, translatedWorldToClip[2].y);
    MeshPassPolyteVoxelStep result;
    result.distance = viewDepth * invRenderSize.y * 2.0 / max(length(up), 1.0e-20);
    const float4 known = float4(densities.x > 0.0 ? densities.x : MeshPassVoxelUvDensity,
                                densities.y > 0.0 ? densities.y : MeshPassVoxelUvDensity,
                                densities.z > 0.0 ? densities.z : MeshPassVoxelUvDensity,
                                densities.w > 0.0 ? densities.w : MeshPassVoxelUvDensity);
    // 두 축 (d, d)와 (-d, d)의 길이가 저마다 픽셀이 덮는 UV가 된다.
    const float diagonal = result.distance * 0.70710678 / max(scale, 1.0e-20);
    result.uv = min(diagonal / known, MeshPassVoxelMaxUvShift);
    result.otherUv = min(diagonal / MeshPassVoxelUvDensity, MeshPassVoxelMaxUvShift);
    return result;
}

// 이웃 자리의 정점 값이다. side는 u가 옮겨 가는 쪽(±1), axis는 위치가 옮겨 가는 방향이다.
VertexInputVaryings MeshPassPolyteVoxelNeighbor(VertexInputVaryings vertex, MeshPassPolyteVoxelStep next, float side,
                                                float3 axis, float2 pixel) {
    vertex.position.xy = pixel;
    vertex.translatedWorldPosition += axis * next.distance;
#if MATERIAL_USES_WPO
    vertex.translatedWorldPositionNoOffsets += axis * next.distance;
#endif
#if STATIC_MESH_CUSTOMIZED_UV_PAIRS > 0
    vertex.texCoords0 += float4(side * next.uv.x, next.uv.x, side * next.uv.y, next.uv.y);
#endif
#if STATIC_MESH_CUSTOMIZED_UV_PAIRS > 1
    vertex.texCoords1 += float4(side * next.uv.z, next.uv.z, side * next.uv.w, next.uv.w);
#endif
#if STATIC_MESH_CUSTOMIZED_UV_PAIRS > 2
    vertex.texCoords2 += float4(side, 1.0, side, 1.0) * next.otherUv;
#endif
#if STATIC_MESH_CUSTOMIZED_UV_PAIRS > 3
    vertex.texCoords3 += float4(side, 1.0, side, 1.0) * next.otherUv;
#endif
    return vertex;
}

// 화면에 놓은 brick 하나다.
struct MeshPassPolyteBrick {
    PolyteVoxelCluster voxels;
    PolyteBrick brick;
    PolyteBrickPlacement placement;
    PolyteTransform transform;
    PolyteBrickProjection projection;
    PolyteBrickFrame frame;
};

MeshPassPolyteBrick LoadMeshPassPolyteBrick(PolyteDrawCluster draw, PolyteCluster cluster, uint brickIndex) {
    const PolytePose pose =
        LoadPolytePose(sceneResources_instanceData, sceneResources_skinData, polyteAttachments, draw.row,
                       draw.attachment, cluster, false);
    MeshPassPolyteBrick result;
    result.voxels = LoadPolyteVoxelCluster(polytePages, draw.place, cluster);
    result.brick = LoadPolyteBrick(polytePages, cluster, brickIndex);
    result.placement = LoadPolyteBrickPlacement(polytePages, sceneResources_skinData, cluster, result.brick, brickIndex,
                                                result.voxels.size, draw.row, pose, false);
    result.transform = MakePolyteTransform(draw.row, GpuSceneCurrentPositionFloat4, GpuSceneCurrentMatrixFloat4,
                                           cameraPositionHigh, cameraPositionLow, translatedWorldToClip);
    result.projection = MakePolyteBrickProjection(translatedWorldToClip);
    result.frame = ProjectPolyteBrick(result.placement, result.transform, result.projection);
    return result;
}

// 광선이 맞은 자리다.
struct MeshPassPolyteVoxelHit {
    uint brickIndex;
    uint voxel;
    // brick 안의 자리(FindPolyteBrickPlace)와 카메라 상대 위치다.
    float3 place;
    float3 translated;
    // SV_Position의 xy와 깊이다.
    float2 pixel;
    float depth;
};

// 이 픽셀, 오른쪽, 아래의 정점 값이다.
MeshPassPolyteCorners MakeMeshPassPolyteVoxelCorners(PolyteDrawCluster draw, PolyteCluster cluster,
                                                     MeshPassPolyteBrick brick, MeshPassPolyteVoxelHit hit) {
    const VertexInputAttributes input =
        LoadMeshPassPolyteVoxel(draw, cluster, brick.voxels, hit.brickIndex, hit.voxel,
                                PolyteUnplacedPosition(brick.brick, brick.voxels.size, hit.place));
    VertexInputVaryings vertex = MeshPassMaterialVertexWithoutOffset(input, draw.row);
    const float viewDepth = mul(float4(hit.translated, 1.0), translatedWorldToClip).w;
    vertex.position = float4(hit.pixel, hit.depth, viewDepth);
#if VERTEX_INPUT_PREVIOUS_POSITION
    // 휜 brick은 단면 하나로 놓이므로 정점 입력이 휜 자리와 조금 다르다. 움직인 만큼만 옮긴다.
    const VertexInputIntermediates intermediates = VertexInputGetIntermediates(input, draw.row);
    VertexInputSetPreviousPosition(vertex, hit.translated + (intermediates.previousTranslatedWorldPosition -
                                                             intermediates.translatedWorldPosition));
#endif
    vertex.translatedWorldPosition.xyz = hit.translated;
#if MATERIAL_USES_WPO
    vertex.translatedWorldPositionNoOffsets = hit.translated;
#endif
    const float3 viewForward =
        float3(translatedWorldToView[0].z, translatedWorldToView[1].z, translatedWorldToView[2].z);
    const float3 toViewer = MaterialPassIsOrthographicView() ? -viewForward : normalize(-hit.translated);
    const float3 normal =
        MeshPassPolyteVoxelNormal(brick.voxels, hit.voxel, normalize(vertex.tangentToWorld2.xyz), toViewer, hit.pixel);
    float3 tangent;
    float3 bitangent;
    BuildOrthonormalBasis(normal, tangent, bitangent);
    vertex.tangentToWorld0.xyz = tangent;
    vertex.tangentToWorld2 = float4(normal, 1.0);
    const uint section = LoadPolyteSection(polytePages, cluster, hit.brickIndex);
    const MeshPassPolyteVoxelStep next = MeshPassPolyteVoxelStepOf(MeshPassPolyteUvDensities(draw.row, section),
                                                                   LoadGpuSceneInstance(draw.row), viewDepth);
    MeshPassPolyteCorners corners;
    corners.center = vertex;
    corners.right =
        MeshPassPolyteVoxelNeighbor(vertex, next, 1.0, MeshPassVoxelAxisX, hit.pixel + float2(1.0, 0.0));
    corners.below =
        MeshPassPolyteVoxelNeighbor(vertex, next, -1.0, MeshPassVoxelAxisY, hit.pixel + float2(0.0, 1.0));
    corners.isFrontFace = true;
    corners.isVoxel = true;
    return corners;
}

#if !MESH_PASS_POLYTE_VOXEL_MEAN_NORMAL
// 보이는 voxel의 픽셀이다. pixel은 SV_Position의 xy, ndc는 그 clip x, y ÷ w, depth는 래스터가 남긴 깊이다.
MeshPassPolyteCorners MeshPassPolyteVoxelCorners(PolyteDrawCluster draw, PolyteCluster cluster, uint brickIndex,
                                                 float2 pixel, float2 ndc, float depth) {
    const MeshPassPolyteBrick brick = LoadMeshPassPolyteBrick(draw, cluster, brickIndex);
    MeshPassPolyteVoxelHit hit;
    hit.brickIndex = brickIndex;
    hit.place = FindPolyteBrickPlace(brick.frame, brick.projection, ndc, depth);
    hit.voxel =
        FindPolyteSurfaceVoxel(polytePages, brick.voxels, brick.brick, brick.frame, brick.projection, ndc, hit.place,
                               brickIndex, uint2(pixel - viewRectMin), MeshPassPolyteNoiseFrame(), draw.place);
    hit.translated = ScreenToTranslatedWorld(pixel, depth);
    hit.pixel = pixel;
    hit.depth = depth;
    return MakeMeshPassPolyteVoxelCorners(draw, cluster, brick, hit);
}
#endif
