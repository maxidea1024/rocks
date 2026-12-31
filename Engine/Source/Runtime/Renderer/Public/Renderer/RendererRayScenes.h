#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/IndirectLighting.h>
#include <Renderer/RadiaRayTracingSettings.h>
#include <Renderer/RayGeometryCache.h>
#include <Renderer/RayHitBins.h>
#include <Renderer/RayOpacityCache.h>
#include <Renderer/RaySceneInstances.h>
#include <Renderer/RaySceneSettings.h>

namespace rocks::render {

// view의 간접광이나 반사가 광선 추적 장면을 쓰는가다(Docs/Design/RayScene 5.1절, 9.2.2절). caps는
// 쓸 수 있는 간접광 방식이다.
ROCKS_RENDERER_API bool ViewTracesIndirectRays(const ViewDesc& view,
                                               const IndirectLightingCaps& caps,
                                               const RadiaRayTracingSettings& settings) noexcept;

// 쓰는 view가 없어진 뒤 광선 추적 장면을 이만큼의 렌더러 프레임 동안 더 둔다.
inline constexpr uint64 RaySceneKeepFrames = 300;

// 광선 추적 장면의 CPU 쪽이다(Docs/Design/RayScene 4장, RYD17): 메시마다의 BLAS 캐시와 마스크의
// 불투명도 테이블 캐시, 히트를 평가하는 묶음 하나씩과 장면마다의 인스턴스를 갖고, 쓰는 view가 있을
// 때만 켠다. Renderer가 하나를 갖는다.
//
// 사용 예(Renderer::ApplyFrame):
//   rayScenes.Update(scene, gpuScene, meshes, materials, packet.views, terrainLods, frame);
//   rayScenes.RemoveMesh(id);                       // 메시 제거
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RendererRayScenes {
public:
    explicit RendererRayScenes(Allocator& allocator) noexcept;
    RendererRayScenes(const RendererRayScenes&) = delete;
    RendererRayScenes& operator=(const RendererRayScenes&) = delete;

    void SetSettings(const RaySceneSettings& settings) noexcept;

    void SetCaps(const RaySceneCaps& caps) noexcept {
        caps_ = caps;
    }

    // Radia가 무엇을 광선으로 추적하는가다. 장면이 필요한 view를 고를 때 본다.
    void SetRadia(const RadiaRayTracingSettings& settings) noexcept {
        radia_ = settings;
    }

    // 설정이 경로 추적을 켰는가다(render.path_tracing.enabled).
    void SetPathTracingEnabled(bool enabled) noexcept {
        pathTracingEnabled_ = enabled;
    }

    void SetIndirectLightingCaps(const IndirectLightingCaps& caps) noexcept {
        indirectLightingCaps_ = caps;
    }

    const RaySceneSettings& Settings() const noexcept {
        return settings_;
    }

    // 설정과 장치가 장면을 만들 수 있는가다.
    bool CanTrace() const noexcept {
        return settings_.enabled && caps_.supported;
    }

    // 히트에서 머티리얼을 평가할 수 있는가다(8.3.4절).
    bool HasHitMaterials() const noexcept {
        return caps_.hitMaterials;
    }

    // 경로 추적 view를 그릴 수 없는 까닭이다(10.1절, 로그에 쓰는 영어). 그릴 수 있으면 null이다.
    const char* PathTracingBlocker() const noexcept;

    // view의 간접광과 반사, 시각화가 하드웨어 광선을 쏘는가다. 거짓이면 Radia는 거리장을 추적한다.
    // 경로 추적 view는 그릴 수 있을 때 참이다.
    bool ViewTracesRays(const ViewDesc& view) const noexcept;

    // 이 방식으로 그리는 view의 간접광이나 반사가 히트를 그 자리에서 비추는가다(8.4절).
    bool ShadesIndirectHits(const IndirectLightingResolution& methods,
                            const PostRadiaSettings& quality) const noexcept {
        return CanTrace() && caps_.hitMaterials &&
               render::ShadesIndirectHits(methods, radia_, quality);
    }

    // view가 광선이 맞은 자리에서 머티리얼을 평가하는가다(8.3절).
    bool ViewShadesRayHits(const ViewDesc& view) const noexcept;

    // 장면 적용 하나를 반영한다(GpuScene::Update와 지형 프레임 자료 뒤). terrainLods에 없는 view는
    // 지형을 넣지 않는다. shadowViews는 광선 추적 그림자를 쓰는 view다. 그 view도 장면을 갖는다.
    // meshPrepares는 장면의 준비 요청(RenderScene::MeshPrepares)이다. views가 비었으면 장면에
    // 무엇이 보이는지 모르므로 판정하지 않고, 광선을 쏘는 view가 없으면 모두 끝낸다. 오류: 할당
    // 실패(다음 적용이 다시 맞춘다).
    Result<void> Update(const RenderScene& scene, const GpuScene& gpuScene,
                        const RenderMeshTable& meshes, const RenderMaterialTable& materials,
                        Span<const ViewDesc> views, Span<const RayTerrainViewLods> terrainLods,
                        uint64 frame, Span<const ViewId> shadowViews = {},
                        Span<RenderMeshPrepareRequest> meshPrepares = {}) noexcept;

    void RemoveMesh(RenderMeshId id) noexcept {
        geometries_.RemoveMesh(id);
        opacity_.RemoveMesh(id);
        hitBins_.RemoveMesh(id);
    }

    void RemoveScene(RenderSceneId scene) noexcept;

    // 켜져 있는가다. 거짓이면 GPU 쪽이 자원을 놓는다.
    bool IsActive() const noexcept {
        return active_;
    }

    RayGeometryCache& Geometries() noexcept {
        return geometries_;
    }

    const RayGeometryCache& Geometries() const noexcept {
        return geometries_;
    }

    RayOpacityCache& Opacity() noexcept {
        return opacity_;
    }

    const RayOpacityCache& Opacity() const noexcept {
        return opacity_;
    }

    // 이번 적용에 히트를 평가하는 view가 없었으면 요청받은 묶음이 없다.
    const RayHitBins& HitBins() const noexcept {
        return hitBins_;
    }

    // 장면의 인스턴스다(켜져 있지 않거나 모르는 장면이면 null).
    RaySceneInstances* FindScene(RenderSceneId scene) noexcept;
    const RaySceneInstances* FindScene(RenderSceneId scene) const noexcept;

private:
    struct SceneEntry {
        SceneEntry(Allocator& allocator, RenderSceneId sceneId) noexcept
            : id(sceneId), instances(allocator) {
        }

        RenderSceneId id;
        RaySceneInstances instances;
    };

    void ReportMissingHitMaterials(const ViewDesc& view) noexcept;
    void Release() noexcept;
    Result<RaySceneInstances*> FindOrCreate(RenderSceneId scene) noexcept;

    Allocator* allocator_;
    RaySceneSettings settings_;
    RaySceneCaps caps_;
    RadiaRayTracingSettings radia_;
    IndirectLightingCaps indirectLightingCaps_{};
    RayGeometryCache geometries_;
    // geometries_의 자리를 빌린다.
    RayOpacityCache opacity_;
    RayHitBins hitBins_;
    Array<UniquePtr<SceneEntry>> scenes_;
    Array<RaySceneViewDesc> views_;
    uint64 lastRequestFrame_ = 0;
    bool active_ = false;
    bool pathTracingEnabled_ = true;
    bool unsupportedReported_ = false;
    bool hitMaterialsReported_ = false;
    bool hitLightingReported_ = false;
};

} // namespace rocks::render
