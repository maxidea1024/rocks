#pragma once

#include "MaterialSceneTerrainWorld.h"

#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/FrameArena.h>
#include <RenderBase/PipelineCache.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderGraph/GraphResourcePool.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/TerrainDrawRecord.h>
#include <Task/WorkerScheduler.h>

namespace sandbox {

// 프레임 하나의 readback이다(view 하나).
struct TerrainWorldSceneFrame {
    explicit TerrainWorldSceneFrame(rocks::Allocator& allocator) noexcept
        : depth(allocator), display(allocator), draws(allocator) {
    }

    // 지형이 덮지 않은 픽셀(깊이가 지우기 값 0 — reversed-Z) 수다.
    rocks::usize ClearPixels() const noexcept;
    // 그린 지형에 그 LOD가 있는가다.
    bool HasLod(rocks::uint32 lod) const noexcept;
    // 모든 지형 그리기가 제 heightmap을 썼는가다(그리기가 없으면 거짓).
    bool HeightmapsReady() const noexcept;
    // 그린 component 수다(지형 테이블 행의 가짓수 — 렌더러가 거부한 component는 빠진다).
    rocks::uint32 DrawnComponents() const noexcept;

    // 픽셀마다 깊이 비트다(D24는 깊이 24 bit만 남긴다).
    rocks::Array<rocks::uint32> depth;
    // 표시 텍스처(RGBA8 sRGB)다.
    rocks::Array<rocks::uint8> display;
    rocks::Array<rocks::render::TerrainDrawRecord> draws;
};

// 장면 TW의 실행 하나가 쓰는 렌더러다(실행마다 새로 만든다).
//
// 사용 예:
//   TerrainWorldSceneRenderer renderer(input);
//   if (renderer.Open()) { renderer.Draw(packet, size, frame); }
//   renderer.Close();   // 소멸 전에 반드시 부른다(handle은 input.removals로 간다)
class TerrainWorldSceneRenderer {
public:
    explicit TerrainWorldSceneRenderer(const TerrainWorldSceneInput& input) noexcept;

    TerrainWorldSceneRenderer(const TerrainWorldSceneRenderer&) = delete;
    TerrainWorldSceneRenderer& operator=(const TerrainWorldSceneRenderer&) = delete;

    bool Open() noexcept;
    // packet(view 하나, 크기 size)을 그리고 깊이·표시·지형 그리기를 읽는다. 실패하면 거짓이고
    // 원인을 출력한다.
    bool Draw(const rocks::render::RendererFramePacket& packet, rocks::IntVec2 size,
              TerrainWorldSceneFrame& out) noexcept;
    void Close() noexcept;
    // handle을 장치에 놓고 input.removals에 적는다(null이면 아무것도 하지 않는다).
    void Retire(rocks::render::RenderHandle handle) noexcept;

private:
    static rocks::render::RendererDesc MakeDesc(rocks::WorkerScheduler& scheduler) noexcept;
    bool ReadTarget(rocks::render::RenderHandle handle, rocks::usize bytes,
                    rocks::Array<rocks::uint8>& out) noexcept;

    const TerrainWorldSceneInput& input_;
    rocks::render::GraphResourcePool pool_;
    rocks::FrameArena arena_;
    rocks::render::PipelineCache cache_;
    rocks::WorkerScheduler scheduler_;
    rocks::render::Renderer renderer_;
    rocks::render::RendererGpu gpu_;
    rocks::uint64 frame_ = 0;
};

} // namespace sandbox
