#pragma once

#include <Base/Types.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <RenderData/RenderLightDesc.h>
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
    // 보내지 않는다(rect — RS9, Plane 반사 capture — RS-T18).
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
    // Unsupported가 Plane 반사 capture인가다(거짓이면 rect — 알림 문구가 다르다).
    bool planeReflectionCapture = false;
    // Sky·ReflectionCapture가 지정 cube를 쓰는가와 그 cubemap 에셋이다(Renderer 30.3절 RS7b5a —
    // 없으면 null, desc의 cubemap handle은 장면 연결이 텍스처 캐시로 채운다).
    bool specifiedCubemap = false;
    AssetId cubemap{};
};

// component를 읽어 역할과 셰이더 값을 채운다(24.3절 desc 계산 — 단위 변환·온도 색·원뿔·source
// 각). 컴포넌트를 빌리는 동안 부르지 않는다.
RenderLightRead ReadRenderLight(World& world, ObjectHandle component) noexcept;

} // namespace rocks
