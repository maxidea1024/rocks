#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderBase/RenderHandle.h>
#include <Renderer/RenderMeshTable.h>

namespace rocks::graphics {
class Device;
}

namespace rocks::render {

// 광선 추적 장면의 지형 격자(TerrainRayGrid.h)의 GPU 캐시다(Docs/Design/RayScene 4.8절). 크기마다
// index 버퍼 하나를 만들고, 정점 stream이 없고 구획이 하나인 메시로 준다. 장치를 닫을 때까지
// 갖는다(크기는 많아야 LOD 수 × 2다).
//
// 사용 예:
//   auto grid = cache.Find(device, handles, 32, 2);
//   if (grid) { job.mesh = grid.Value(); }
//   cache.Release(retired);   // 장치를 닫을 때
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API TerrainRayGridCache {
public:
    explicit TerrainRayGridCache(Allocator& allocator) noexcept;
    TerrainRayGridCache(const TerrainRayGridCache&) = delete;
    TerrainRayGridCache& operator=(const TerrainRayGridCache&) = delete;

    // 크기의 격자다(없으면 만든다). 포인터는 Release까지 유효하다. 오류: 크기가 틀리거나 장치
    // 버퍼를 만들지 못했다. 실패한 크기는 다시 만들지 않고 DependencyFailed다(처음만 알린다).
    Result<const RenderMesh*> Find(graphics::Device& device, RenderHandleTable& handles,
                                   uint32 sideVertices, uint32 subsections) noexcept;

    // 모든 버퍼를 retired로 넘기고 비운다.
    void Release(Array<RenderHandle>& retired) noexcept;

private:
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : mesh(allocator) {
        }

        uint32 sideVertices = 0;
        uint32 subsections = 0;
        RenderHandle indices;
        RenderMesh mesh;
    };

    Result<void> Create(graphics::Device& device, RenderHandleTable& handles,
                        Entry& entry) noexcept;

    Allocator* allocator_;
    Array<UniquePtr<Entry>> entries_;
};

} // namespace rocks::render
