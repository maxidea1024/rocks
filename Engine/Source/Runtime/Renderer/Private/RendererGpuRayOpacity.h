#pragma once

#include <Renderer/RayOpacityEvaluator.h>
#include <Renderer/RayVertexDeformer.h>
#include <Renderer/RendererGpu.h>

#include "RendererMaterialDraw.h"
#include "RendererMeshDraw.h"

namespace rocks::render {

// 마스크 머티리얼의 셰이더로 불투명도 테이블을 쓴다(Docs/Design/RayScene 8.2.3절). parameters는
// 장면 자원과 시스템 텍스처를 모두 채운 것이다.
class RendererGpu::RayOpacityPasses final : public RayOpacityEvaluator {
public:
    RayOpacityPasses(RendererGpu& gpu, SceneBuffers& buffers, const MeshPassParameters& parameters,
                     Array<ImportedTexture>& importedTextures) noexcept
        : gpu_(gpu), buffers_(buffers), parameters_(parameters),
          importedTextures_(importedTextures), evaluators_(*gpu.allocator_),
          sources_(*gpu.allocator_), dispatches_(*gpu.allocator_) {
    }

    Result<bool> PlanOpacity(const SceneGpuFrame& frame, const RayOpacityJob& job,
                             const RenderMesh& mesh,
                             Array<ImportedBuffer>& imported) noexcept override;
    Result<void> AddOpacityPass(const SceneGpuFrame& frame, GraphBufferView output,
                                uint32& completed) noexcept override;

private:
    static constexpr uint32 NotReady = 0xFFFF'FFFFu;

    // 마스크를 평가하는 머티리얼 하나다.
    struct Evaluator {
        const MaterialGpu* material = nullptr;
        graphics::PipelineHandle pipeline;
        const MaterialDraw* draw = nullptr;
    };

    // 메시 하나의 정점과 index를 읽는 파라미터와 레코드의 stream 칸이다.
    struct MeshSource {
        const RenderMesh* mesh = nullptr;
        const MeshPassParameters* parameters = nullptr;
        GraphBuffer vertices;
        GraphBuffer indices;
        shader::ShaderUint4 streams[RayDeformStreamUint4Count] = {};
    };

    struct Dispatch {
        RayOpacityJob job;
        uint32 evaluator = 0;
        uint32 source = 0;
    };

    Result<uint32> EvaluatorOf(const SceneGpuFrame& frame, RenderMaterialId id) noexcept;
    Result<uint32> SourceOf(const SceneGpuFrame& frame, RenderMeshId id, const RenderMesh& mesh,
                            Array<ImportedBuffer>& imported) noexcept;
    Result<GraphBufferView> UploadRecords(const SceneGpuFrame& frame) noexcept;
    Result<void> FillParameters(const SceneGpuFrame& frame, GraphBufferView records,
                                GraphPassAccesses& accesses) noexcept;

    RendererGpu& gpu_;
    SceneBuffers& buffers_;
    const MeshPassParameters& parameters_;
    Array<ImportedTexture>& importedTextures_;
    Array<Evaluator> evaluators_;
    Array<MeshSource> sources_;
    Array<Dispatch> dispatches_;
};

} // namespace rocks::render
