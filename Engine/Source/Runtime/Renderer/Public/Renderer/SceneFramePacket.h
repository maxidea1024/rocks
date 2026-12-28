#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Meta/LaneTransfer.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/LightShaft.h>
#include <Renderer/PostChainSettings.h>
#include <Renderer/RendererSystemSettings.h>
#include <Renderer/SparseVolumeTextureStreamingSettings.h>
#include <Renderer/SubsurfaceProfileAtlas.h>
#include <Renderer/TerrainRenderSettings.h>
#include <Renderer/VolumetricCloud.h>

namespace rocks::render {

class SceneLaneRenderer;

// 장면 프레임 설정이다(Docs/Design/Renderer 41.6c절 RS14c — 렌더 lane은 설정을 읽지 않으므로
// 게임 lane이 읽어 싣는다). maxAnisotropy가 0이면 장치 기본 이방성을 건드리지
// 않는다(Renderer 33.2절). terrain은 지형 렌더 설정이다(45.2.9절 TNR1b3 —
// TerrainRenderSettingsFromCVars).
struct SceneFrameSettings {
    SubsurfaceSamplingChannel subsurfaceSamplingChannel =
        SubsurfaceSamplingChannel::MaxMeanFreePath;
    uint32 maxAnisotropy = 0;
    // render.sparse_volume_texture(48.8절 4)다.
    bool sparseVolumeTextures = true;
    // render.sparse_volume_texture.streaming.*(48.9절 9)다.
    SparseVolumeTextureStreamingSettings sparseVolumeTextureStreaming;
    TerrainRenderSettings terrain;
    // 후처리 사슬 설정이다(PostChainSettingsFromCVars).
    PostChainSettings postChain;
    // 볼륨 구름 설정이다(VolumetricCloudSettingsFromCVars).
    VolumetricCloudSettings volumetricCloud;
    // 그 밖의 실행 중 렌더러 설정이다(RendererSystemSettingsFromCVars — 53.1절 FU1).
    RendererSystemSettings system;
};

// 게임 lane이 RenderLane::SubmitFrame으로 넘기는 장면 프레임 packet이다(41.6c절 RS14c). 목록은
// 그 프레임 slot의 arena 안이다(LaneSceneRenderer::Frame::Arena —
// RenderSceneConnection::BuildFrame이 거기에 만든다). renderer는 렌더 lane 쪽 객체 주소다(게임
// 주소가 아니다).
struct SceneFramePacket {
    SceneLaneRenderer* renderer = nullptr;
    Span<const RendererFramePacket> scenes;
    Span<const RenderSceneId> removedScenes;
    SceneFrameSettings settings;
    // 바뀔 때만 그리는 view(ViewDesc::realtimeUpdate가 거짓)가 있는가다. Submit이 채운다.
    bool hasPausedViews = false;
};

} // namespace rocks::render

ROCKS_LANE_TRANSFERABLE(rocks::render::SceneFramePacket);
