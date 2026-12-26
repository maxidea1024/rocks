#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/DeviceTypes.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderBase/UtilityShaderTypes.h>

// 지형의 높이나 weight를 render target에 그리는 렌더 lane 작업이다(Docs/Design/Terrain 17.9.5절).
// 무엇을 어디에 그릴지는 게임 lane이 모두 정하고(WorldIntegration TerrainTargetPlan), 여기서는
// 층마다 지우고 그리기만 한다.
//
// 사용 예(게임 lane):
//   TerrainTargetDrawing drawing(allocator);
//   drawing.target = target.handle;
//   drawing.desc = target.desc;
//   drawing.slices.TryPushBack(graphics::ClearColor{});      // 층 0
//   drawing.draws.TryPushBack(draw);                         // 층 순서
//   lane.PostResource(Move(drawing), &DrawTerrainTargetOnLane);
namespace rocks::render {

// component 하나를 층 하나에 그리는 값이다.
struct TerrainTargetDraw {
    TerrainTargetConstants constants;
    // 이 밖의 픽셀에는 닿지 않는다.
    graphics::ScissorRect scissor;
    // 나가는 채널마다 읽는 텍스처다. 높이는 첫째만 쓴다. 읽지 않는 칸은 null이다.
    RenderHandle sources[TerrainTargetSourceCount];
    uint32 slice = 0;
};

// render target 하나의 mip 0에 그릴 모든 것이다.
struct TerrainTargetDrawing {
    explicit TerrainTargetDrawing(Allocator& allocator) noexcept
        : slices(allocator), draws(allocator) {
    }

    RenderHandle target;
    // 만들 때의 값이다.
    graphics::TextureDesc desc;
    bool isWeight = false;
    // 층마다 지우는 색이다. 수는 desc의 층 수다.
    Array<graphics::ClearColor> slices;
    // 층의 순서로 놓인다. 같은 층에서는 뒤의 것이 위에 그려진다.
    Array<TerrainTargetDraw> draws;
};

// 렌더 lane 작업이다: 층마다 pass 하나로 지우고 그 층의 draws를 그린다. 끝나면 mip 0은 셰이더가
// 읽을 수 있는 상태다. 나머지 mip은 건드리지 않는다(GenerateRenderTargetMipsOnLane).
//
// 셰이더와 파이프라인은 lane 처리기의 EngineResources()에서 얻는다. 대상의 장치 텍스처가
// 없으면(만들지 못했거나 이미 Retire) 아무것도 하지 않는다. 처리기가 자원을 내놓지 않거나, 읽을
// 텍스처가 하나라도 없거나, 파이프라인을 만들지 못하면 대상을 지우지 않고 Error를 남긴다(같은
// 까닭이 이어지면 한 번만). 기록하다가 실패하면(장치나 업로드 공간) 그 층까지만 그려져 있을 수
// 있다. 그때도 mip 0은 읽을 수 있는 상태다.
ROCKS_RENDERBASE_API void DrawTerrainTargetOnLane(RenderLaneContext& context,
                                                  TerrainTargetDrawing& drawing) noexcept;

} // namespace rocks::render

ROCKS_LANE_TRANSFERABLE(rocks::render::TerrainTargetDrawing);
