#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/RadiaLights.h>
#include <Renderer/RadiaProbeGpu.h>
#include <Renderer/RayHitGatherGpu.h>
#include <Renderer/VolumetricCloudShadow.h>

// Radia의 광선이 맞은 자리를 그 자리에서 비추는 데 필요한 것이다(Docs/Design/RayScene 8.4절). 렌더
// lane에서만 부른다.
//
// 사용 예:
//   RadiaHitLighting lighting;
//   lighting.surfaces = &surfaces;   // RayHitSurfaceSource
//   lighting.shaders = &shaders;     // OpenRadiaHitLighting
//   UploadRadiaHitLights(graph, lights, lighting);
//   ... // atlas와 구름 그림자
//   inputs.hitLighting = &lighting;  // RadiaProbeInputs
namespace rocks::render {

struct SceneGpuFrame;

// 히트마다 머티리얼을 평가하는 것이다. Radia의 pass가 광선을 쏠 때마다 부른다.
class RayHitSurfaceSource {
public:
    // 돌려주는 raw 읽기 view는 광선마다 표면 하나다(RayTracing/RaySurface.rsh).
    virtual Result<GraphBufferView> AddSurfaces(const SceneGpuFrame& frame,
                                                const RayHitSurfaceRequest& request) noexcept = 0;

    // 광선이 많아 장치의 버퍼에 담지 못해 surface cache로 비추는 것을 알린다.
    virtual void ReportTooManyRays(uint64 rayCount) noexcept = 0;

protected:
    ~RayHitSurfaceSource() = default;
};

// 열린 CS들이다. 엔진 집합에 없거나 장치가 받지 않으면 닫혀 있다.
struct RadiaHitLightingShaders {
    // 한 번만 튕기는 광선의 히트를 비춘다.
    RadiaProbeShaderPass lighting;
    // 여러 번 튕기는 반사의 히트를 비추고 다음 광선을 고르는 것과, 그 광선을 쏘는 것이다(8.4.7절).
    RadiaProbeShaderPass paths;
    RadiaProbeShaderPass bounce;

    bool IsOpen() const noexcept {
        return lighting.shader.map != nullptr && paths.shader.map != nullptr &&
               bounce.shader.map != nullptr;
    }
};

// view 하나의 것이다. pass를 넣는 동안만 읽는다.
struct RadiaHitLighting {
    RayHitSurfaceSource* surfaces = nullptr;
    const RadiaHitLightingShaders* shaders = nullptr;
    // 모은 광원의 자료와 그 수다(RadiaLightUse::RayHits).
    GraphBufferView lights;
    uint32 lightCount = 0;
    // 그 가운데 local 광원의 수다.
    uint32 localLightCount = 0;
    GraphTexture lightProfileAtlas;
    GraphTexture rectLightAtlas;
    // 다음 광선의 무게를 정하는 표다. 여러 번 튕기는 반사가 있으면 필요하다.
    GraphTexture preintegratedGf;
    // subsurface profile과 specular profile의 atlas다. 경로 추적이 있으면 필요하다.
    GraphTexture subsurfaceProfileAtlas;
    GraphTexture specularProfileAtlas;
    // sky light의 확산 SH다. skyLit이면 히트가 surface cache의 간접광 대신 가리지 않은 하늘빛을
    // 받는다(9.2.3절 — 간접광이 Radia가 아닌 view).
    GraphTexture skyIrradiance;
    bool skyLit = false;
    // 없는 광원은 1×1 검정이다.
    GraphTexture cloudShadowMaps[VolumetricCloudShadowMaxLights];
};

// 히트를 비추는 CS를 연다. 셰이더 집합에 없거나 장치가 받지 않으면 out을 닫힌 채 두고 성공이다.
// 오류: 자원 map 오류.
ROCKS_RENDERER_API Result<void> OpenRadiaHitLighting(Allocator& allocator, ShaderSet& shaders,
                                                     const SharedConstantSlotTable& slots,
                                                     RadiaHitLightingShaders& out) noexcept;

// 광원의 자료를 올려 out.lights와 out.lightCount, out.localLightCount에 둔다. 광원이 없어도 버퍼는
// 있다. 오류: 할당 실패.
ROCKS_RENDERER_API Result<void> UploadRadiaHitLights(RenderGraph& graph, const RadiaLights& lights,
                                                     RadiaHitLighting& out) noexcept;

} // namespace rocks::render
