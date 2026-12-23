#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 전역 거리장의 렌더러 설정이다(Docs/Design/Renderer 37.5c절 3.5 — CVar
// render.distance_fields.global.*).
struct GlobalDistanceFieldSettings {
    // 모든 view가 전역 거리장을 요청한 것으로 본다(진단·시험).
    bool keep = false;
    // clipmap의 축마다 voxel 수다. 28의 배수로 올린다.
    uint32 resolution = 252;
    // 가장 작은 clipmap의 반 크기(cm)다. 다음 것은 두 배씩 크다.
    float clipmapExtent = 2500.0f;
    uint32 clipmaps = 4;
    // 한 프레임에 갱신하는 clipmap 수다. staggeredUpdates가 거짓이면 모두 갱신한다.
    uint32 updatesPerFrame = 2;
    bool staggeredUpdates = true;
    // 거짓이면 갱신할 때마다 clipmap 전체를 다시 만든다.
    bool partialUpdates = true;
    // 이미 만든 것을 그대로 두고 갱신하지 않는다(진단).
    bool freeze = false;
    // 움직이지 않는 객체를 따로 합쳐 둔다.
    bool separateStatic = true;
    // atlas가 담는 page의 비율(전체 page 대비)이다.
    float occupancy = 0.3f;
    // 이보다 반지름이 작은 메시는 넣지 않는다(cm와 voxel 수 가운데 큰 쪽).
    float minMeshRadius = 20.0f;
    float minMeshRadiusVoxels = 0.5f;
    // cull 칸의 객체 목록 크기를 정하는 칸마다 평균 수다.
    uint32 objectsPerCell = 512;
    // clipmap 해상도 대비 mip이 거친 배율이다.
    uint32 mipFactor = 4;
    // 메시 거리장의 고운 mip이 올라오면 가까운 clipmap 둘을 다시 합친다.
    bool recompositeStreamed = true;
    // 빠르게 움직이는 카메라에 맞춘다: 더 적게 갱신하고, 더 넓게 덮고, 움직이는 쪽으로 민다.
    bool fastCamera = false;
    // 빠른 카메라에서 민 거리가 1초에 남는 비율이다.
    float cameraOffsetDecay = 0.7f;

    bool operator==(const GlobalDistanceFieldSettings&) const noexcept = default;
};

} // namespace rocks::render
