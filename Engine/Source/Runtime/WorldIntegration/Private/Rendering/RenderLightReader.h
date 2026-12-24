#pragma once

#include <World/Lights/LightProfileBrightness.h>
#include <Base/Types.h>
#include <GraphicsTypes/TextureDimension.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <RenderData/RenderDecalDesc.h>
#include <RenderData/RenderHeterogeneousVolumeDesc.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RenderLocalFogVolumeDesc.h>
#include <RenderData/RenderReflectionCaptureDesc.h>

namespace rocks {

class World;

// 광원 컴포넌트의 장면 역할이다(Docs/Design/Renderer 24.3절 RS1b — 송신 때 정한다).
enum class RenderLightRole : uint8 {
    // 아직 읽지 않았다.
    Unresolved,
    // directional·point·spot(RenderLightDesc로 보낸다).
    Light,
    // sky light(장면에 하나 — 가장 최근 것).
    Sky,
    // height fog(장면에 하나 — 첫 것, Renderer 28.2절).
    Fog,
    // sky atmosphere(장면에 하나 — 가장 최근 것, Renderer 28.5절).
    SkyAtmosphere,
    // Sphere·Box 반사 capture(Renderer 30.3절 RS7b — RenderReflectionCaptureDesc로 보낸다).
    ReflectionCapture,
    // 지역 안개 볼륨(Renderer 40.5e절 LFV1 — RenderLocalFogVolumeDesc로 보낸다).
    LocalFogVolume,
    // 볼륨 구름(장면에 하나 — 가장 최근 것, Renderer 44.5a절 VC1).
    VolumetricCloud,
    // 이종 볼륨(Renderer 47.5a절 HV1 — RenderHeterogeneousVolumeDesc로 보낸다).
    HeterogeneousVolume,
    // decal(Renderer 30.5절 RS7d — RenderDecalDesc로 보낸다).
    Decal,
    // 보내지 않는다(Plane 반사 capture — Renderer 53.9절 FUD17).
    Unsupported,
    // 광원 컴포넌트가 아니거나 사라졌다.
    Missing
};

// 컴포넌트에서 읽은 렌더 값이다.
struct RenderLightRead {
    RenderLightRole role = RenderLightRole::Missing;
    render::RenderLightDesc light;
    render::RenderSkyLightDesc sky;
    render::RenderHeightFogDesc fog;
    render::RenderSkyAtmosphereDesc atmosphere;
    render::RenderReflectionCaptureDesc capture;
    render::RenderLocalFogVolumeDesc localFogVolume;
    render::RenderVolumetricCloudDesc cloud;
    // 이종 볼륨 값이다(material은 장면 연결이 채운다).
    render::RenderHeterogeneousVolumeDesc heterogeneousVolume;
    // decal 값이다(material은 장면 연결이 채운다).
    render::RenderDecalDesc decal;
    // Unsupported가 Plane 반사 capture인가다(거짓이면 rect — 알림 문구가 다르다).
    bool planeReflectionCapture = false;
    // 광원이 지정 texture를 쓰는가, 그 에셋과 요구 차원이다: Sky·ReflectionCapture의 지정 cube
    // (Renderer 30.3절 RS7b5a — 없으면 null), rect light의 source texture(Texture2D — 32.14.5절
    // RS9e2c, 에셋이 있을 때만 씀). desc의 handle은 장면 연결이 텍스처 캐시로 채운다.
    bool specifiedTexture = false;
    AssetId texture{};
    graphics::TextureDimension textureDimension = graphics::TextureDimension::TextureCube;
    // local 광원(point·spot·rect)의 IES profile 에셋이다(Renderer 32.14.6절 RS9e3 — 없으면 null,
    // 장면 연결이 TextureLightProfile만 쓴다).
    AssetId profileTexture{};
    // 머티리얼 에셋이다(없으면 null): local 광원의 광원 함수 머티리얼(Renderer 32.14.7절 RS9e4 —
    // 장면 연결이 LightFunction 영역 Ready 머티리얼만 desc.lightFunctionMaterial에 싣는다)과 볼륨
    // 구름 머티리얼(44.5a절 VC1 — Ready 머티리얼만 cloud.material에 싣는다)과 이종 볼륨
    // 머티리얼(47.5a절 HV1 — Ready 머티리얼만 heterogeneousVolume.material에 싣는다)과 decal
    // 머티리얼(30.5절 RS7d — Ready 머티리얼만 decal.material에 싣는다)이다.
    AssetId material{};
};

// component를 읽어 역할과 셰이더 값을 채운다(24.3절 desc 계산 — 단위 변환·온도 색·원뿔·source
// 각). profile은 쓸 수 있는 IES profile의 밝기 값이다(32.14.6절 — 장면 연결이 풀었을 때만, 아니면
// IES 없는 밝기). 컴포넌트를 빌리는 동안 부르지 않는다.
RenderLightRead ReadRenderLight(World& world, ObjectHandle component,
                                const LightProfileBrightness& profile = {}) noexcept;

} // namespace rocks
