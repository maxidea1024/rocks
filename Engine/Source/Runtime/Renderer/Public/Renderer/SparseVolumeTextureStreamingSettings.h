#pragma once

#include <Base/Types.h>

namespace rocks::render {

// sparse volume texture 스트리밍 설정이다(Docs/Design/Renderer 48.9절 9 — CVar
// render.sparse_volume_texture.streaming.*). 게임 lane이 읽어(SparseVolumeTextureStreamingSetting)
// SceneFrameSettings로 넘기고 렌더 lane의 스트리밍 관리자가 받는다.
struct SparseVolumeTextureStreamingSettings {
    // 모든 요청을 blocking으로 낸다(UE ForceBlockingRequests).
    bool forceBlockingRequests = false;
    // 0 → 1로 바뀐 다음 갱신이 root 밖 모든 tile을 내린다(1회성 디버그 — UE
    // EmptyPhysicalTileTextures, 다시 하려면 0으로 뒀다가 1).
    bool emptyPhysicalTileTextures = false;
    // 진행 읽기 수 상한(고리 크기 — 진행 읽기가 없을 때 바뀐다)이다.
    uint32 maxPendingRequests = 8192;
    // 읽기 하나의 목표 크기(KiB, 0 이하 = 제한 없음)다.
    int32 requestSizeKiB = -1;
    // 대역 상한(MiB/s, 0 이하 = 끔)이다.
    int32 bandwidthLimitMiB = 512;
    // 이만큼 갱신 동안 요청이 없던 instance를 지운다.
    int32 instanceCleanupThreshold = 5;
    // instance 창 반지름(프레임)이다.
    float instanceWindowSize = 5.0f;
    // 요청의 프레임 속도 대신 추정값을 쓴다.
    bool forceEstimateFrameRate = false;
    // 대역·미리 받기 크기를 이 byte 단위로 올린다.
    int32 requestSizeGranularity = 128 * 1024;
};

} // namespace rocks::render
