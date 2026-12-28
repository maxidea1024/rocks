#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderData/RenderIds.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/DistanceFieldGpu.h>
#include <Renderer/GlobalDistanceFieldGpu.h>
#include <Renderer/PostShaderPass.h>
#include <Renderer/RadiaLightingUpdate.h>
#include <Renderer/RadiaRadiosityLayout.h>
#include <Renderer/RadiaRaySceneBinding.h>
#include <Renderer/RadiaSceneQuality.h>
#include <Renderer/RadiaSceneGpu.h>
#include <Renderer/RadiaSettings.h>
#include <Renderer/RadiaSurfaceGpu.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/VolumetricCloudShadow.h>

namespace rocks::graphics {
class Device;
}

namespace rocks::render {

class RadiaSurfaceCache;
class SharedConstantSlotTable;

// 간접광의 SH 계수 atlas(빨강·초록·파랑)의 수다.
inline constexpr usize RadiosityProbeAtlasCount = 3;

// surface cache 조명의 CS들이다. 엔진 집합에 없으면 IsOpen이 거짓이다.
struct RadiaLightingShaders {
    PostShaderPass move;
    PostShaderPass place;
    PostShaderPass histogram;
    PostShaderPass bucket;
    PostShaderPass tiles;
    PostShaderPass arguments;
    PostShaderPass tileLights;
    PostShaderPass shadow;
    // directional 광원에 메시마다의 거리장을 추적하는 shadow다(37.5i절).
    PostShaderPass meshShadow;
    // 광선 추적 장면에 쏘는 shadow다(Docs/Design/RayScene 5.4절). 셰이더 집합이나 장치가 받지
    // 않으면 닫혀 있고 위의 둘을 쓴다.
    PostShaderPass rayShadow;
    PostShaderPass direct;
    PostShaderPass combine;
    // 그림자 격자를 채우는 셋이다.
    PostShaderPass shadowObjects;
    PostShaderPass shadowTiles;
    PostShaderPass shadowOffsets;
    // 간접광의 다섯과, 새 간접광을 atlas로 옮기며 합치는 combine이다(37.5k절).
    PostShaderPass radiosityTiles;
    PostShaderPass radiosityTrace;
    // rayShadow와 같은 까닭으로 닫혀 있을 수 있다.
    PostShaderPass radiosityRayTrace;
    PostShaderPass radiosityFilter;
    PostShaderPass radiosityProbes;
    PostShaderPass radiosityIntegrate;
    PostShaderPass storeIndirect;
    // 공유 상수를 읽는 일곱의 자리다. 닫힌 CS의 것은 비어 있다.
    SharedConstantSlotMap tileLightsSlots;
    SharedConstantSlotMap shadowSlots;
    SharedConstantSlotMap meshShadowSlots;
    SharedConstantSlotMap rayShadowSlots;
    SharedConstantSlotMap directSlots;
    SharedConstantSlotMap radiosityTraceSlots;
    SharedConstantSlotMap radiosityRayTraceSlots;

    bool IsOpen() const noexcept {
        return combine.map != nullptr;
    }
};

// 엔진 집합에서 연다. 집합에 없으면 비워 두고 NotFound다.
ROCKS_RENDERER_API Result<void> OpenRadiaLightingShaders(Allocator& allocator, ShaderSet& shaders,
                                                         const SharedConstantSlotTable& slots,
                                                         RadiaLightingShaders& out) noexcept;

// 장치가 조명 atlas의 형식(RG11B10Ufloat·RGBA16Float)을 storage 텍스처로 쓸 수 있는가다.
ROCKS_RENDERER_API bool RadiaLightingSupported(const graphics::Device& device) noexcept;

// 장면의 조명 atlas다. 그것을 준비한 그래프의 pass를 넣는 동안만 쓴다.
struct RadiaLightingBinding {
    // 직접광과 간접광의 조도 × 고정 노출 배율과, 표면에서 나가는 밝기 × 고정 노출 배율이다.
    // radiosity가 꺼져 있으면 indirect는 0이다.
    GraphTexture direct;
    GraphTexture indirect;
    GraphTexture final;
    // 페이지마다 조명별로 마지막으로 비춘 프레임과 비춘 횟수다(raw — Shared/RadiaLightingLayout.h).
    GraphBuffer pageUpdates;
    // 한 변의 texel 수다.
    uint32 size = 0;
};

// 장면의 조명 자원이다(시험·진단의 되읽기). 없으면 모두 null이다.
struct RadiaLightingHandles {
    RenderHandle direct;
    RenderHandle indirect;
    RenderHandle final;
    // 간접광의 광선(타일 자리마다 반구의 모든 방향)과 SH 계수다. radiosity가 꺼져 있으면 null이다.
    RenderHandle rays;
    RenderHandle probes[RadiosityProbeAtlasCount];
    RenderHandle pageUpdates;
};

// 비추는 view 하나다. 첫 view는 공유 상수 View의 view다.
struct RadiaLightingView {
    const RenderView* view = nullptr;
    GlobalDistanceFieldBinding field{};
    // 광선을 쏠 장면이다. 없으면 이 view는 거리장을 추적한다.
    RadiaRaySceneBinding rays{};
};

struct RadiaLightingInputs {
    // View와 CloudShadowSampling, radiosity가 켜져 있으면 SkyLight도 묶여 있어야 한다.
    const SharedConstantBindings* bindings = nullptr;
    RadiaSettings settings;
    RadiaSceneQuality quality;
    RadiaSceneBinding scene;
    RadiaSurfaceBinding surface;
    // 하나에서 RadiaLightingMaxViews개까지다. radiosity가 켜져 있으면 모두 객체 격자가 있어야 한다.
    Span<const RadiaLightingView> views{};
    const RadiaLights* lights = nullptr;
    // 메시마다의 거리장과 지형의 카드로 추적하는 directional 광원의 격자와, 장면의 거리장 객체다.
    // 격자가 비면 모든 광원이 전역 거리장을 추적하고 meshFields를 읽지 않는다. 있으면 객체나 지형이
    // 하나 이상이어야 한다.
    Span<const RadiaShadowGrid> shadowGrids{};
    DistanceFieldBinding meshFields{};
    double firstClipmapExtent = 0.0;
    GraphTexture lightProfileAtlas;
    GraphTexture rectLightAtlas;
    GraphTexture cloudShadowMaps[VolumetricCloudShadowMaxLights];
    // 아무것도 맞지 않은 간접광 광선이 읽는 하늘빛 큐브다. radiosity가 켜져 있으면 있어야 한다.
    GraphTexture skyCube;
};

// 장면마다의 조명 atlas를 갖고, 프레임마다 정한 양의 타일을 다시 비춘다(Docs/Design/Renderer
// 37.5h·37.5k절). RendererGpu가 하나를 갖는다.
//
// 사용 예(장면 pass 앞):
//   (void)lighting.Prepare(frame, settings, quality, sceneBinding, surfaceBinding, scene);
//   ... // 카드를 임시 캡처 atlas에 그린다
//   (void)lighting.RecordMove(frame, cache, scene);
//   (void)surfaces.RecordUpdate(...);
//   (void)lighting.RecordPlace(frame, surfaceBinding, scene);
//   (void)lighting.RecordLighting(frame, inputs, scene);   // Radia를 쓰는 첫 view에서
//   RadiaLightingBinding binding;
//   if (lighting.FindBinding(scene, frame.number, binding)) { ... }
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RadiaLightingGpu {
public:
    explicit RadiaLightingGpu(Allocator& allocator) noexcept : scenes_(allocator) {
    }

    RadiaLightingGpu(const RadiaLightingGpu&) = delete;
    RadiaLightingGpu& operator=(const RadiaLightingGpu&) = delete;

    void SetShaders(RadiaLightingShaders&& shaders) noexcept;

    bool IsOpen() const noexcept {
        return shaders_.IsOpen();
    }

    // 화면 probe의 pass가 간접 dispatch 인자를 만드는 셰이더를 함께 쓴다.
    const RadiaLightingShaders& Shaders() const noexcept {
        return shaders_;
    }

    // 장면의 자원을 이 그래프에 둔다. 새로 만든 atlas는 0이고 모든 페이지를 처음부터 비춘다. atlas
    // 크기가 바뀌거나 radiosity를 켜고 끄면 모두 새로 만들고, radiosity의 간격·해상도만 바뀌면
    // 광선과 SH 계수만 새로 만든다(비춘 조명은 남는다). quality는 RecordLighting에 넘기는 것과
    // 같아야 한다. 이번 프레임에 Radia를 쓰는 view가 없으면 null이고, 직전 값을 그대로 쓴다.
    // 페이지가 늘면 갱신 기록을 옮긴 큰 버퍼로 바꾼다.
    // 셰이더가 없으면 아무것도 하지 않는다. 오류: 할당·장치 자원 실패(그 그래프에는 binding이
    // 없다).
    Result<void> Prepare(const SceneGpuFrame& frame, const RadiaSettings& settings,
                         const RadiaSceneQuality* quality, const RadiaSceneBinding& radiaScene,
                         const RadiaSurfaceBinding& surface, RenderSceneId scene) noexcept;

    // 다시 찍은 페이지의 옛 직접광과 간접광을 임시 텍스처로 읽는 pass와, 그것을 새 자리에 쓰는
    // pass를 넣는다. 둘 사이에 RadiaSurfaceGpu::RecordUpdate를 부른다. 준비하지 않았거나 찍은
    // 페이지가 없으면 아무것도 넣지 않는다. 오류: 할당·그래프·파이프라인 오류.
    Result<void> RecordMove(const SceneGpuFrame& frame, const RadiaSurfaceCache& surfaceCache,
                            RenderSceneId scene) noexcept;
    Result<void> RecordPlace(const SceneGpuFrame& frame, const RadiaSurfaceBinding& surface,
                             RenderSceneId scene) noexcept;

    // 이번 몫의 타일을 골라 비추고, 간접광을 추적하고, 최종 조명을 합친다. 준비하지 않았거나
    // 갱신량이 0이면 아무것도 넣지 않는다. 오류: 입력이 비면 InvalidArgument, 그 밖은
    // 할당·그래프·파이프라인 오류.
    Result<void> RecordLighting(const SceneGpuFrame& frame, const RadiaLightingInputs& inputs,
                                RenderSceneId scene) noexcept;

    // 이 프레임의 Prepare가 준비한 장면이다. 없으면 거짓이다.
    bool FindBinding(RenderSceneId scene, uint64 frameNumber,
                     RadiaLightingBinding& out) const noexcept;

    RadiaLightingHandles Handles(RenderSceneId scene) const noexcept;

    void RemoveScene(RenderSceneId scene, Array<RenderHandle>& retired) noexcept;
    void Release(Array<RenderHandle>& retired) noexcept;

private:
    struct SceneEntry {
        RenderSceneId scene;
        RadiaLightingHandles handles;
        // 이 그래프의 자원이다.
        GraphTexture direct;
        GraphTexture indirect;
        GraphTexture final;
        GraphTexture rays;
        GraphTexture probes[RadiosityProbeAtlasCount];
        GraphBuffer pageUpdates;
        uint32 size = 0;
        RadiaRadiosityLayout radiosity;
        // 광선과 SH 계수를 만든 프레임 + 1이다. 그 앞에 간접광을 비춘 페이지의 계수는 없다.
        uint32 radiosityFirstFrame = 0;
        // 마지막으로 Radia를 쓴 view의 값이다.
        float lightingQuality = 1.0f;
        float diffuseColorBoost = 1.0f;
        uint32 pageCapacity = 0;
        uint64 preparedFrame = NumericLimits<uint64>::Max();
        // 이번에 만든 atlas라 옛 조명이 없다.
        bool created = false;
        // RecordMove가 넣은 것이다(RecordPlace가 읽는다).
        GraphBufferView movePages;
        GraphBufferView moveTiles;
        GraphTexture moved;
        GraphTexture movedIndirect;
        uint32 moveTileCount = 0;

        void Release(Array<RenderHandle>& retired) noexcept;
    };

    SceneEntry* Find(RenderSceneId scene) noexcept;
    const SceneEntry* Find(RenderSceneId scene) const noexcept;
    // 준비한 장면이다. 없으면 null이다.
    SceneEntry* FindPrepared(RenderSceneId scene, uint64 frameNumber) noexcept;
    Result<void> PrepareAtlases(const SceneGpuFrame& frame, uint32 size,
                                const RadiaRadiosityLayout& radiosity, SceneEntry& entry) noexcept;
    Result<void> PreparePageUpdates(const SceneGpuFrame& frame, uint32 pageCount,
                                    SceneEntry& entry) noexcept;

    RadiaLightingShaders shaders_;
    Array<SceneEntry> scenes_;
};

} // namespace rocks::render
