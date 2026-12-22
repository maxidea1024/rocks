#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <RenderBase/RenderHandle.h>
#include <Renderer/TerrainSharedGeometry.h>

namespace rocks::graphics {
class Device;
}

namespace rocks::render {

// 공유 기하 하나의 GPU 자원이다(Docs/Design/Renderer 45.2.10절 TNR1b3b1). 키는 (subsection 칸 수,
// subsection 수)이고 정점·index 버퍼는 렌더 handle이다(장치 수명 — TerrainGeometryCache가 놓는다).
struct TerrainGeometryGpu {
    uint32 subsectionSizeQuads = 0;
    uint32 numSubsections = 0;
    RenderHandle vertices;
    RenderHandle indices;
    graphics::IndexFormat indexFormat = graphics::IndexFormat::UInt16;
    uint32 lodCount = 0;
    TerrainLodIndexRange lods[TerrainMaxLodCount];
    // 만들기가 실패한 키다(Error는 한 번 — 장치가 그대로인 동안 다시 만들지 않는다).
    bool failed = false;
};

// 지형 component들이 함께 쓰는 정점·LOD index 버퍼의 GPU 캐시다(45.2.10절 TNR1b3b1 — UE
// FLandscapeSharedBuffers). 첫 요청 때 BuildTerrainSharedGeometry로 자료를 만들어 장치 버퍼로
// 올리고 렌더 handle 테이블에 잇는다(기본 정점 stream과 같은 길). 같은 키는 같은 항목을 돌려준다.
//
// 사용 예:
//   TerrainGeometryCache cache(allocator);
//   auto geometry = cache.Find(device, handles, 63, 2, retired);
//   if (geometry) {
//       const TerrainLodIndexRange lod = geometry.Value()->lods[2];
//   }
//   cache.Release(retired);   // 장치를 닫을 때
//
// 스레드: 렌더 lane만 쓴다. 수명: handle 테이블과 장치보다 짧아야 한다(Release가 handle을 넘긴다).
class ROCKS_RENDERER_API TerrainGeometryCache {
public:
    explicit TerrainGeometryCache(Allocator& allocator) noexcept;

    TerrainGeometryCache(const TerrainGeometryCache&) = delete;
    TerrainGeometryCache& operator=(const TerrainGeometryCache&) = delete;

    // 키의 공유 기하다(없으면 만든다). 반환 포인터는 다음 Find·Release까지 유효하다. 만들다 만
    // handle(정점 버퍼를 만든 뒤 index 버퍼 실패 등)은 retired로 넘긴다(호출자가 retire한다).
    // 오류: 크기가 UE 크기가 아니면 InvalidArgument(BuildTerrainSharedGeometry — 항목을 남기지
    // 않는다), 장치 버퍼·handle 실패는 그 오류다(장치의 InvalidArgument도 실패 항목이다). 실패한
    // 키는 다시 만들지 않고 다음부터 DependencyFailed다(첫 실패만 Error 로그).
    Result<const TerrainGeometryGpu*> Find(graphics::Device& device, RenderHandleTable& handles,
                                           uint32 subsectionSizeQuads, uint32 numSubsections,
                                           Array<RenderHandle>& retired) noexcept;

    // 모든 handle을 retired로 넘기고 항목을 비운다(장치 닫기 — 호출자가 retire한다).
    void Release(Array<RenderHandle>& retired) noexcept;

    usize Size() const noexcept {
        return entries_.Size();
    }

private:
    // sizeRejected는 BuildTerrainSharedGeometry가 크기를 거부했을 때만 참이다(장치 오류와 가른다).
    Result<void> Create(graphics::Device& device, RenderHandleTable& handles,
                        TerrainGeometryGpu& entry, Array<RenderHandle>& retired,
                        bool& sizeRejected) noexcept;

    Allocator* allocator_;
    Array<TerrainGeometryGpu> entries_;
};

} // namespace rocks::render
