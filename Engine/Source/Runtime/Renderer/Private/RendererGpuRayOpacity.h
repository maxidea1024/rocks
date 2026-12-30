#pragma once

#include <Renderer/RayOpacityEvaluator.h>
#include <Renderer/RayVertexDeformer.h>
#include <Renderer/RendererGpu.h>

#include "RayMeshSources.h"
#include "RendererGpuRayMaterial.h"
#include "RendererMaterialDraw.h"
#include "RendererMeshDraw.h"

namespace rocks::render {

// 마스크 머티리얼의 셰이더로 불투명도 테이블을 쓴다(Docs/Design/RayScene 8.2.3절). parameters는
// 장면 자원과 시스템 텍스처를 모두 채운 것이다.
class RendererGpu::RayOpacityPasses final : public RayOpacityEvaluator {
public:
    RayOpacityPasses(RendererGpu& gpu, const RenderScene& renderScene, SceneBuffers& buffers,
                     const MeshPassParameters& parameters,
                     Array<ImportedTexture>& importedTextures) noexcept
        : gpu_(gpu), renderScene_(renderScene), buffers_(buffers), parameters_(parameters),
          importedTextures_(importedTextures), evaluators_(*gpu.allocator_),
          sources_(*gpu.allocator_), dispatches_(*gpu.allocator_) {
    }

    uint64 OpacityTextures(const SceneGpuFrame& frame, RenderMaterialId material) noexcept override;
    Result<RayOpacityPlan> PlanOpacity(const SceneGpuFrame& frame, const RayOpacityJob& job,
                                       const RenderMesh* mesh,
                                       Array<ImportedBuffer>& imported) noexcept override;
    Result<void> AddOpacityPass(const SceneGpuFrame& frame, GraphBufferView output,
                                uint32& completed) noexcept override;

private:
    // EvaluatorOf가 번호 대신 주는 값이다: 준비되는 중이거나, 쓸 셰이더가 없다.
    static constexpr uint32 NotReady = 0xFFFF'FFFFu;
    static constexpr uint32 NoEvaluator = NotReady - 1;

    // 마스크를 평가하는 머티리얼 셰이더 하나다. 상수와 텍스처는 owner의 것이다.
    struct Evaluator {
        const MaterialGpu* owner = nullptr;
        const MaterialGpu* passes = nullptr;
        graphics::PipelineHandle pipeline;
        const MaterialDraw* draw = nullptr;
    };

    struct Dispatch {
        RayOpacityJob job;
        uint32 evaluator = 0;
        uint32 source = 0;
        // 지형만 채운다: MeshDraw의 정점 입력 레코드와 LOD 블록의 시작, heightmap이다.
        uint32 inputRecord = 0;
        uint32 lodBlock = 0;
        GraphTexture heightmap;
    };

    Result<uint32> EvaluatorOf(const SceneGpuFrame& frame, RenderMaterialId id,
                               RayMeshInput input) noexcept;
    Result<RayOpacityPlan> PlanMesh(const SceneGpuFrame& frame, const RenderMesh& mesh,
                                    Array<ImportedBuffer>& imported, Dispatch& out) noexcept;
    Result<RayOpacityPlan> PlanTerrain(const SceneGpuFrame& frame, Array<ImportedBuffer>& imported,
                                       Dispatch& out) noexcept;
    Result<GraphBufferView> UploadRecords(const SceneGpuFrame& frame) noexcept;

    RendererGpu& gpu_;
    const RenderScene& renderScene_;
    SceneBuffers& buffers_;
    const MeshPassParameters& parameters_;
    Array<ImportedTexture>& importedTextures_;
    Array<Evaluator> evaluators_;
    RayMeshSources sources_;
    Array<Dispatch> dispatches_;
    TerrainDrawFrame terrainFrame_;
};

} // namespace rocks::render
