#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/RuntimeVirtualTextureWaits.h>
#include <Renderer/VirtualTexturePage.h>

namespace rocks::render {

class GpuScene;
class RenderHandleTable;
class RenderMaterialTable;
class RenderMeshTable;
class RenderScene;
struct RuntimeVirtualTextureSurface;

// 페이지 하나의 묶음이다. RuntimeVirtualTextureDraws::batches의 구간이고, 앞의 것부터 그려야 한다.
struct RuntimeVirtualTexturePageDraws {
    uint32 firstBatch = 0;
    uint32 batchCount = 0;
    // 빠진 것이다(RuntimeVirtualTextureDraws::waits의 구간). 아직 준비되지 않은 머티리얼이나
    // heightmap이거나, GPU 행을 받지 못했거나 상한에 걸린 것(Retry)이다. 있으면 나중에 다시 그려야
    // 한다.
    uint32 firstWait = 0;
    uint32 waitCount = 0;
};

// 한 프레임에 그릴 런타임 가상 텍스처 페이지들의 묶음이다.
struct RuntimeVirtualTextureDraws {
    explicit RuntimeVirtualTextureDraws(Allocator& allocator) noexcept
        : indices(allocator), batches(allocator), pages(allocator), waits(allocator) {
    }

    // 용량은 남긴다.
    void Clear() noexcept {
        indices.Clear();
        batches.Clear();
        pages.Clear();
        waits.Clear();
        undrawn = 0;
    }

    // 그릴 인스턴스의 GPU 행이다. InstanceBatch::offset과 count가 가리킨다. 지형의 묶음은 쓰지
    // 않으므로 묶음이 있어도 비어 있을 수 있다.
    Array<uint32> indices;
    Array<InstanceBatch> batches;
    // 넘긴 페이지마다 하나씩, 넘긴 순서다.
    Array<RuntimeVirtualTexturePageDraws> pages;
    Array<RuntimeVirtualTextureWait> waits;
    // indices의 상한 때문에 그리지 못한 인스턴스 수다.
    uint32 undrawn = 0;
};

// 그릴 것을 고를 때 읽는 장면이다. 가리키는 것은 부르는 동안 그대로여야 한다.
struct RuntimeVirtualTextureDrawSource {
    const RenderScene& scene;
    const GpuScene& gpuScene;
    const RenderMeshTable& meshes;
    const RenderMaterialTable& materials;
    const RenderHandleTable& handles;
};

// surface의 페이지마다 그릴 물체와 그 LOD, 순서를 정해 out 끝에 붙인다(Docs/Design/VirtualTexture
// 6.2절). 장면이 같으면 카메라와 상관없이 늘 같은 결과다. 이 가상 텍스처에 낼 값이 없는 머티리얼의
// 섹션은 빠진다. 아직 컴파일하는 머티리얼의 섹션도 빠지고 그 페이지의 waits에 적는다. 지형은 같은
// 우선순위의 다른 물체보다 먼저 그린다(6.4절). maxIndices는 out.indices 전체의 상한이다. 넘으면
// 넘는 만큼 그리지 않고 out.undrawn에 센다. 오류: 할당 실패. out의 내용은 쓰지 않는다.
//
// 사용 예:
//   auto added = AppendRuntimeVirtualTextureDraws(source, surface, pages, limit, scratch, draws);
//   for (const RuntimeVirtualTexturePageDraws& page : draws.pages) {
//       Record(draws.batches.View().Slice(page.firstBatch, page.batchCount));
//   }
//
// 스레드: 렌더 lane 전용이다.
ROCKS_RENDERER_API Result<void>
AppendRuntimeVirtualTextureDraws(const RuntimeVirtualTextureDrawSource& source,
                                 const RuntimeVirtualTextureSurface& surface,
                                 Span<const VirtualTexturePage> pages, usize maxIndices,
                                 Allocator& scratch, RuntimeVirtualTextureDraws& out) noexcept;

} // namespace rocks::render
