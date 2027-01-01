#include <Renderer/RaySceneInstances.h>

#include <Core/Diagnostics/Log.h>
#include <Renderer/RaySceneSettings.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RendererLog.h>

#include "RaySceneSections.h"

// 메시를 바꾸기 전의 준비 요청을 판정한다(Docs/Design/Renderer 53.14.8절).
namespace rocks::render {

void RaySceneInstances::JudgeMeshPrepares(const RenderScene& scene, const RenderMeshTable& meshes,
                                          const RenderMaterialTable& materials,
                                          RayGeometryCache& geometries, RayOpacityCache& opacity,
                                          Span<const RaySceneViewDesc> views,
                                          const RaySceneSettings& settings, uint64 frame,
                                          Span<RenderMeshPrepareRequest> requests) noexcept {
    for (RenderMeshPrepareRequest& request : requests) {
        if (!request.source->IsWaiting()) {
            continue;
        }

        const uint32 row = request.instance.slot.index;
        const bool traced = row < rows_.Size() && rows_[row].tracedUpdate == update_;
        const RaySurfaceKind surface = RaySurfaceOf(scene, row, views, settings);
        const RenderMesh* const mesh = meshes.Find(request.mesh);
        // 광선이 지금 이 물체를 보지 않으면 지킬 그림이 없다.
        if (!traced || surface == RaySurfaceKind::None || mesh == nullptr) {
            request.source->Finish();
            continue;
        }

        bool isReady = true;
        // 움직이는 표면의 BLAS는 인스턴스의 것이라 미리 만들 수 없다. 바꾼 프레임에 상한과 상관없이
        // 빌드한다(RayGeometry::urgent).
        if (surface == RaySurfaceKind::Shared) {
            auto slot = geometries.Request(request.mesh, *mesh, frame);
            if (slot && (slot.Value() == NoRayGeometry ||
                         geometries.Slot(slot.Value()).state == RayGeometryState::Unusable)) {
                // 바꾸면 광선에 보이지 않는 메시다. 기다려도 같다.
                request.source->Finish();
                continue;
            }

            isReady = slot && geometries.Slot(slot.Value()).state == RayGeometryState::Built;
        }

        isReady = ArePreparedSectionsReady(*mesh, materials, settings, opacity,
                                           rows_[row].tracedGpuRow, request) &&
                  isReady;
        ++request.checks;
        if (!isReady && request.checks < RenderMeshPrepareRequest::MaxChecks) {
            continue;
        }

        if (!isReady && !prepareTimeoutReported_) {
            prepareTimeoutReported_ = true;
            Log::Info(LogRenderer,
                      "Mesh {Mesh} was not ready for the ray scene after {Count} frames; instance "
                      "{Instance} switches to it anyway (reported once per scene)",
                      request.mesh.slot.index, request.checks, row);
        }

        request.source->Finish();
    }
}

// 섹션마다 그릴 머티리얼이 정해졌고 필요한 불투명도 테이블이 있는가다. 테이블은 갱신마다 요청해,
// 요청이 없는 것을 놓는 규칙에 걸리지 않게 한다.
bool RaySceneInstances::ArePreparedSectionsReady(const RenderMesh& mesh,
                                                 const RenderMaterialTable& materials,
                                                 const RaySceneSettings& settings,
                                                 RayOpacityCache& opacity, uint32 gpuRow,
                                                 const RenderMeshPrepareRequest& request) noexcept {
    bool isReady = true;
    for (uint32 section = 0; section < static_cast<uint32>(mesh.sections.Size()); ++section) {
        const uint32 triangles = mesh.sections[section].indexCount / 3;
        if (triangles == 0) {
            continue;
        }

        const MeshSectionMaterial chosen =
            ChooseMeshSectionMaterial(materials, request.materials[section], false);
        isReady = isReady && chosen.choice != SectionMaterialChoice::Wait;
        const RenderMeshSection& own = mesh.sections[section];
        const uint32 flags =
            RaySectionFlagsOf(RayGeometryFlagsOf(chosen.material, pathTraced_),
                              !own.disabled && own.visibleInRayTracing, own.castShadow);
        const RayOpacityUse use = RayOpacityUseOf(flags, chosen.material, pathTraced_);
        if (use == RayOpacityUse::None || !settings.opacity) {
            continue;
        }

        RayOpacityKey key{request.mesh, section, chosen.id};
        key.transmission = use == RayOpacityUse::Transmission;
        RayOpacityRef table;
        const bool requested = opacity.Request(table, key, {triangles, gpuRow}).IsOk();
        isReady = requested && opacity.IsSettled(table) && isReady;
    }

    return isReady;
}

} // namespace rocks::render
