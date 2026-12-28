#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/GlobalDistanceFieldClipmaps.h>
#include <Renderer/GlobalDistanceFieldGpu.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/TerrainFieldScene.h>
#include <RendererShaders/RendererShaderParameters.h>

#include "EngineComputeDispatch.h"
#include "RendererMaterialDraw.h"

namespace rocks::render {

// 전역 거리장 층 하나의 갱신에 끼우는 지형 pass들이다(Docs/Design/Renderer 37.5s절 3.2). 갱신
// 상자와 겹치는 지형만 고르고, 텍스처가 같은 것끼리 한 pass로 묶는다. 고른 지형이 없으면 아무
// pass도 넣지 않는다.
//
// 사용 예(GlobalDistanceFieldGpu::UpdateLayer):
//   GlobalDistanceFieldTerrainPasses terrains(frame, shaders, imported, allocator);
//   (void)terrains.Select(entries, placed, layout, clipmap, boxes, thickness);
//   auto marks = terrains.AddPageMarks(constants, pageList, pages, arguments); // page를 잡기 앞
//   ...
//   (void)terrains.AddComposite(constants, targets, arguments);                // 메시를 합친 뒤
//   (void)terrains.AddObjects(constants, targets, arguments);                  // 메시를 적은 뒤
class GlobalDistanceFieldTerrainPasses {
public:
    // 합치기와 객체 격자가 읽고 쓰는 것이다.
    struct Targets {
        GraphBufferView compositePages;
        GraphBufferView pageTable;
        GraphTextureView pageAtlas;
        GraphTextureView coverageAtlas;
        GraphBufferView pageObjects;
    };

    GlobalDistanceFieldTerrainPasses(const SceneGpuFrame& frame,
                                     const GlobalDistanceFieldShaders& shaders,
                                     Array<ImportedTexture>& imported,
                                     Allocator& allocator) noexcept;
    GlobalDistanceFieldTerrainPasses(const GlobalDistanceFieldTerrainPasses&) = delete;
    GlobalDistanceFieldTerrainPasses& operator=(const GlobalDistanceFieldTerrainPasses&) = delete;

    // 이 갱신에 닿는 지형을 골라 올린다. thickness는 voxel 단위다.
    Result<void> Select(Span<const TerrainFieldEntry> entries,
                        const GlobalDistanceFieldClipmap& placed,
                        const GlobalDistanceFieldLayout& layout, uint32 clipmap,
                        Span<const GlobalDistanceFieldUpdateBox> boxes, double thickness) noexcept;

    bool IsEmpty() const noexcept {
        return batches_.IsEmpty();
    }

    // 지형이 가까운 page를 표시하고 표시를 담은 raw view를 낸다. pageCount는 표의 자리 수다.
    Result<GraphBufferView> AddPageMarks(const GlobalDistanceFieldUpdateConstants& constants,
                                         GraphBufferView pages, uint32 pageCount,
                                         const engine_compute::IndirectGroups& groups) noexcept;
    Result<void> AddComposite(const GlobalDistanceFieldUpdateConstants& constants,
                              const Targets& targets,
                              const engine_compute::IndirectGroups& groups) noexcept;
    Result<void> AddObjects(const GlobalDistanceFieldUpdateConstants& constants,
                            const Targets& targets,
                            const engine_compute::IndirectGroups& groups) noexcept;

private:
    // 텍스처가 같은 지형 묶음이다.
    struct Batch {
        GraphTexture heightmap;
        GraphTexture holes;
        uint32 first = 0;
        uint32 count = 0;
    };

    template <typename Parameters>
    void BindTerrains(const Batch& batch, Parameters& parameters) const noexcept;
    static GlobalDistanceFieldUpdateConstants
    BatchConstants(const GlobalDistanceFieldUpdateConstants& constants,
                   const Batch& batch) noexcept;

    const SceneGpuFrame& frame_;
    const GlobalDistanceFieldShaders& shaders_;
    Array<ImportedTexture>& imported_;
    Array<Batch> batches_;
    Array<shader::ShaderFloat4> rows_;
    GraphBufferView rowView_;
};

// 세 CS의 이름이다(셰이더를 열 때 쓴다).
graphics::PipelineBindingNames GlobalFieldTerrainPagesNames() noexcept;
graphics::PipelineBindingNames GlobalFieldTerrainCompositeNames() noexcept;
graphics::PipelineBindingNames GlobalFieldTerrainObjectsNames() noexcept;

} // namespace rocks::render
