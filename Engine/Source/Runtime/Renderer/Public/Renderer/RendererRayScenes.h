#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/RayGeometryCache.h>
#include <Renderer/RaySceneInstances.h>
#include <Renderer/RaySceneSettings.h>

namespace rocks::render {

// 쓰는 view가 없어진 뒤 광선 추적 장면을 이만큼의 렌더러 프레임 동안 더 둔다.
inline constexpr uint64 RaySceneKeepFrames = 300;

// 광선 추적 장면의 CPU 쪽이다(Docs/Design/RayScene 4장, RYD17): 메시마다의 BLAS 캐시 하나와
// 장면마다의 인스턴스를 갖고, 쓰는 view가 있을 때만 켠다. Renderer가 하나를 갖는다.
//
// 사용 예(Renderer::ApplyFrame):
//   rayScenes.Update(scene, gpuScene, meshes, materials, packet.views, frame);
//   rayScenes.RemoveMesh(id);                       // 메시 제거
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RendererRayScenes {
public:
    explicit RendererRayScenes(Allocator& allocator) noexcept;
    RendererRayScenes(const RendererRayScenes&) = delete;
    RendererRayScenes& operator=(const RendererRayScenes&) = delete;

    void SetSettings(const RaySceneSettings& settings) noexcept {
        settings_ = settings;
        geometries_.SetTriangleBudget(settings.buildTrianglesPerFrame);
    }

    void SetCaps(const RaySceneCaps& caps) noexcept {
        caps_ = caps;
    }

    const RaySceneSettings& Settings() const noexcept {
        return settings_;
    }

    // view의 광선을 하드웨어로 추적하는가다. 거짓이면 그 view는 거리장을 추적한다.
    bool ViewTracesRays(const ViewDesc& view) const noexcept;

    // 장면 적용 하나를 반영한다(GpuScene::Update 뒤). 오류: 할당 실패(다음 적용이 다시 맞춘다).
    Result<void> Update(const RenderScene& scene, const GpuScene& gpuScene,
                        const RenderMeshTable& meshes, const RenderMaterialTable& materials,
                        Span<const ViewDesc> views, uint64 frame) noexcept;

    void RemoveMesh(RenderMeshId id) noexcept {
        geometries_.RemoveMesh(id);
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

    // 장면의 인스턴스다(켜져 있지 않거나 모르는 장면이면 null).
    RaySceneInstances* FindScene(RenderSceneId scene) noexcept;

private:
    struct SceneEntry {
        SceneEntry(Allocator& allocator, RenderSceneId sceneId) noexcept
            : id(sceneId), instances(allocator) {
        }

        RenderSceneId id;
        RaySceneInstances instances;
    };

    void Release() noexcept;
    Result<RaySceneInstances*> FindOrCreate(RenderSceneId scene) noexcept;

    Allocator* allocator_;
    RaySceneSettings settings_;
    RaySceneCaps caps_;
    RayGeometryCache geometries_;
    Array<UniquePtr<SceneEntry>> scenes_;
    Array<RaySceneViewDesc> views_;
    uint64 lastRequestFrame_ = 0;
    bool active_ = false;
    bool unsupportedReported_ = false;
};

} // namespace rocks::render
