#pragma once

#include <Base/Types.h>
#include <RenderData/RenderIds.h>

// sparse volume texture 스트리밍 요청이다(Docs/Design/Renderer 48.9절 2 — UE Request_GameThread).
// byte를 읽는 경계는 RenderStreamSource다(part = 프레임 index, offset 0 = 첫 streaming tile).
namespace rocks::render {

// 요청 flag다(UE EStreamingRequestFlags).
inline constexpr uint8 RenderSparseVolumeTextureRequestBlocking = 1u << 0;
inline constexpr uint8 RenderSparseVolumeTextureRequestHasFrameRate = 1u << 1;

// 스트리밍 요청 하나다(UE Request_GameThread — 48.9절 2). 프레임 packet마다 새로 보낸다.
struct RenderSparseVolumeTextureRequest {
    RenderSparseVolumeTextureId id;
    // 재생 맥락(컴포넌트 등)의 열쇠다. 같은 열쇠·가까운 프레임의 요청이 instance 하나를 이룬다.
    uint32 instanceKey = 0;
    // 재생 속도(프레임/초 — HasFrameRate일 때)다.
    float frameRate = 0.0f;
    // 요청 프레임(실수 — 내림이 프레임 index)과 mip(실수 — 소수부는 그 mip page의 일부)이다.
    float frame = 0.0f;
    float mip = 0.0f;
    // 게임 lane 시각(초)이다. 프레임 속도를 추정할 때 쓴다(벽시계 대신 — 48.9절 2).
    double time = 0.0;
    uint8 flags = 0;
};

} // namespace rocks::render
