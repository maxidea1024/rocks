#pragma once

#include <Core/Memory/SharedPtr.h>
#include <RenderData/RenderVolumeLightmapStatus.h>
#include <StaticLightingWorld/Preview/LightmapPreviewVolume.h>
#include <StaticLightingWorld/VolumeLightmapLoad.h>

namespace rocks {

// 렌더러에 보낸 볼륨 라이트맵 하나가 빌려 주는 것이다(Docs/Design/Renderer 30.6.11절 RS7e4). 렌더
// lane이 status에 쓰고 load나 preview의 byte를 읽으므로, 볼륨을 뺀 packet의 lane 마커가 도달할
// 때까지 RenderSceneConnection이 쥔다(RetireVolumeLightmap). byte는 렌더러가 복사한 뒤 먼저 놓는다.
struct RenderVolumeLightmapHold {
    render::RenderVolumeLightmapStatus status;
    // 등록부의 볼륨이면 load, 굽는 중의 볼륨이면 preview다.
    SharedPtr<VolumeLightmapLoad> load;
    SharedPtr<const LightmapPreviewVolume> preview;
};

} // namespace rocks
