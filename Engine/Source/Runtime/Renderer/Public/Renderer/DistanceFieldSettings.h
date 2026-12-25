#pragma once

#include <Base/Types.h>
#include <Renderer/GlobalDistanceFieldSettings.h>

namespace rocks::render {

// 장면 거리장의 렌더러 설정이다(Docs/Design/Renderer 37.5b절 3.5 — CVar render.distance_fields.*).
struct DistanceFieldSettings {
    // 거짓이면 거리장을 쓰지 않는다.
    bool enabled = true;
    // 쓰는 view가 없어도 장면 거리장을 유지한다.
    bool keepScene = false;
    // atlas 깊이가 이만큼(brick 단위)에 가까워지면 고운 mip을 더 읽지 않는다(UE
    // r.DistanceFields.BrickAtlasMaxSizeZ).
    uint32 atlasMaxDepth = 32;
    // 한 프레임에 올리는 byte 상한이다. 가장 거친 mip은 세지 않는다(UE
    // r.DistanceFields.TextureUploadLimitKBytes).
    uint64 uploadLimitBytes = 8192ull * 1024ull;
    // 0이 아니면 모든 메시가 이만큼의 mip을 올린다(UE r.DistanceFields.Debug.ForceNumMips).
    uint32 forceMips = 0;
    // 표면을 넓히는 양(가장 고운 mip의 voxel 대비)이다(UE r.DistanceFields.SurfaceBiasExpand).
    float surfaceExpand = 0.25f;
    // 메시 거리장 시각화를 객체마다의 색 없이 그린다(37.5d절).
    bool visualizeMonochrome = false;
    // 전역 거리장이다.
    GlobalDistanceFieldSettings global;
};

// 장치가 거리장을 지원하는가와 만들 수 있는 atlas 깊이(brick 단위)다(37.5b절 RDD16).
struct DistanceFieldCaps {
    bool supported = false;
    uint32 atlasDepthLimit = 0;
    // 전역 거리장도 만들 수 있다(37.5c절 RDD23).
    bool global = false;
    // 전역 거리장이 있고, Radia의 조명 atlas도 만들 수 있다(37.5h절).
    bool radia = false;
};

} // namespace rocks::render
