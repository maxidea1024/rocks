#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderMeshPrepare.h>
#include <Renderer/ElementRangeAllocator.h>

namespace rocks::render {

struct RenderMesh;

inline constexpr uint32 NoRayGeometry = NumericLimits<uint32>::Max();
inline constexpr uint64 NoRayUpdateFrame = NumericLimits<uint64>::Max();

// 요청이 없는 메시의 BLAS를 이만큼의 렌더러 프레임 동안 더 둔다(Docs/Design/RayScene 4.1절). 준비
// 요청이 게임 lane에 약속한 수이기도 하다.
inline constexpr uint64 RayGeometryKeepFrames = RenderMeshPrepareKeepFrames;

// 삼각형 테이블이 담는 삼각형 수의 상한이다(4 byte씩 512 MB).
inline constexpr uint32 MaxRayTriangles = 1u << 27;

enum class RayGeometryState : uint8 {
    // 빈 칸이다.
    Free,
    // 빌드를 기다린다.
    Pending,
    // BLAS와 삼각형 테이블이 있다.
    Built,
    // 빌드할 수 없는 메시다. 메시를 지울 때까지 다시 시도하지 않는다.
    Unusable
};

// 인스턴스 하나가 갖는 BLAS의 칸이다. 요청하는 쪽이 들고 있는다.
struct RayDeformedGeometryRef {
    uint32 slot = NoRayGeometry;
    uint64 serial = 0;
};

// 움직이는 메시의 모양이다(4.7·4.10절).
struct RayDeformShape {
    // 모양의 해시다. 0이면 프레임마다 다르다.
    uint64 stamp = 0;
    // 머티리얼의 WPO를 평가한다. 거짓이면 정점 입력의 모양만 쓴다.
    bool worldOffset = true;
    // 정점을 물체 공간에서 거울상으로 놓아 앞면이 시계 방향이다(4.10절 — 스플라인 메시).
    bool mirrored = false;
};

// 지형 BLAS의 모양과 정점을 쓰는 데 필요한 값이다(4.8절).
struct RayTerrainGeometry {
    // subsection 한 변의 정점 수(그 LOD의 격자)다. 0이면 지형이 아니다.
    uint32 sideVertices = 0;
    // 한 변의 subsection 수다.
    uint32 subsections = 0;
    // 정점 셰이더가 LOD에 더하는 값과, view의 LOD 블록 번호다.
    uint32 lodBias = 0;
    uint32 lodBlock = 0;
    // 정점을 평가하는 머티리얼이다.
    RenderMaterialId material;

    constexpr bool IsTerrain() const noexcept {
        return sideVertices != 0;
    }

    bool operator==(const RayTerrainGeometry&) const noexcept = default;
};

// BLAS 하나의 상태다. 메시마다 하나이거나, 움직이는 표면이면 인스턴스마다 하나다(4.7절).
struct RayGeometry {
    RenderMeshId mesh;
    // 칸을 얻을 때마다 새 값이다(0은 없음). GPU 쪽이 놓고 다시 얻은 칸을 이것으로 가른다.
    uint64 serial = 0;
    uint64 requestedFrame = 0;
    // 삼각형 테이블의 자리다.
    uint32 firstTriangle = 0;
    uint32 triangleCount = 0;
    // 삼각형이 있는 구획 수다(BLAS의 geometry 수).
    uint32 sectionCount = 0;
    RayGeometryState state = RayGeometryState::Free;
    // 인스턴스 하나의 것이다. 정점을 다시 쓰고 갱신한다.
    bool deformed = false;
    // 그 인스턴스의 장면 행(지형이면 지형 테이블의 행)과 GPU Scene 행이다. 이번 적용이 요청한
    // 칸에서만 뜻이 있다.
    uint32 row = 0;
    uint32 gpuRow = 0;
    // 정점을 마지막으로 쓴 프레임이다.
    uint64 updatedFrame = NoRayUpdateFrame;
    // 정점에 머티리얼의 WPO를 더한다(지형은 terrain.material이 정한다).
    bool worldOffset = true;
    // 앞면이 시계 방향이다(RayDeformShape::mirrored).
    bool mirrored = false;
    // 장면에 보이던 움직이는 표면이 메시를 바꿨다. 한 프레임도 비지 않게 상한과 상관없이 먼저
    // 빌드한다(FUD47).
    bool urgent = false;
    // 지형이면 그 값이다.
    RayTerrainGeometry terrain;
    // 요청한 모양의 해시와 BLAS가 담은 모양의 해시다. 0이면 프레임마다 다르다.
    uint64 shape = 0;
    uint64 builtShape = 0;
};

// 렌더 메시마다, 그리고 움직이는 인스턴스와 지형 component마다의 BLAS를 언제 빌드하고 갱신하고
// 놓을지 정한다(Docs/Design/RayScene 4.1절과 4.7절, 4.8절). 저장소와 명령은 GPU 쪽(RaySceneGpu)이
// 맡는다. 장면들이 하나를 함께 쓴다.
//
// 사용 예(장면 적용 하나):
//   cache.BeginRequests(frame);
//   auto slot = cache.Request(mesh, meshes, frame);          // 인스턴스마다. 같은 메시는 한 번만
//   센다
//   for (uint32 pending : cache.Pending()) {                 // GPU 쪽
//       if (!cache.CanBuild(pending)) { break; }
//       ... 빌드 기록 ...
//       cache.MarkBuilt(pending);
//   }
//   for (uint32 built : cache.Updates()) {                   // 움직이는 표면
//       ... 정점과 갱신 기록 ...
//       cache.MarkUpdated(built);
//   }
//   cache.RemoveMesh(id);                                    // 메시 제거
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RayGeometryCache {
public:
    explicit RayGeometryCache(Allocator& allocator) noexcept;

    // 한 프레임의 삼각형 상한이다(RaySceneSettings::buildTrianglesPerFrame).
    void SetTriangleBudget(uint32 triangles) noexcept {
        budget_ = triangles;
    }

    // 장면 적용 하나의 요청을 시작한다. 기다리는 목록을 비우고, 오래 요청이 없던 메시를 놓는다.
    void BeginRequests(uint64 frame) noexcept;

    // 메시의 칸을 준다. 처음이면 삼각형 테이블의 자리를 잡고 Pending으로 둔다. 삼각형 테이블이
    // 가득 찼으면 한 번 알리고 NoRayGeometry다. 오류: 할당 실패(그대로).
    Result<uint32> Request(RenderMeshId id, const RenderMesh& mesh, uint64 frame) noexcept;

    // 움직이는 인스턴스의 칸을 준다. ref는 그 인스턴스가 앞서 받은 칸이고, 메시가 바뀌었으면 옛
    // 칸을 바로 놓는다. 그 칸이 빌드된 것이었으면 새 칸은 urgent다. shape의 해시가 빌드된 칸의 것과
    // 같으면 갱신하지 않는다. 나머지는 Request와 같다.
    Result<uint32> RequestDeformed(RayDeformedGeometryRef& ref, RenderMeshId id,
                                   const RenderMesh& mesh, uint32 row, uint32 gpuRow, uint64 frame,
                                   const RayDeformShape& shape = {}) noexcept;

    // 지형 component의 칸을 준다(4.8절). 격자의 크기가 바뀌면(LOD) 옛 칸을 바로 놓는다. shape는
    // 모양의 해시이고, 빌드된 칸의 것과 같으면 갱신하지 않는다. 0이면 프레임마다 갱신한다.
    // 나머지는 RequestDeformed와 같다.
    Result<uint32> RequestTerrain(RayDeformedGeometryRef& ref, const RayTerrainGeometry& terrain,
                                  uint32 row, uint32 gpuRow, uint64 shape, uint64 frame) noexcept;

    // 이번 BeginRequests 뒤에 요청받은 Pending 칸들이다. urgent가 앞이고 나머지는 요청 순이다.
    Span<const uint32> Pending() const noexcept {
        return pending_.View();
    }

    // 이번 BeginRequests 뒤에 요청받은 빌드된 칸 가운데 정점을 다시 써야 하는 것이다.
    Span<const uint32> Updates() const noexcept {
        return updates_.View();
    }

    // 이번 프레임의 상한 안에서 이 칸을 빌드할 수 있는가다. 프레임의 첫 빌드와 urgent는 늘 된다.
    // planned는
    // 이미 빌드하기로 했지만 MarkBuilt하지 않은 칸들이다.
    bool CanBuild(uint32 slot, uint32 plannedCount = 0, uint32 plannedTriangles = 0) const noexcept;

    // 빌드를 기록했다.
    void MarkBuilt(uint32 slot) noexcept;

    // 움직이는 표면의 정점과 갱신을 기록했다.
    void MarkUpdated(uint32 slot) noexcept;

    // 이 칸의 BLAS를 이번 프레임의 장면에 넣을 수 있는가다. 움직이는 표면은 이번 프레임에 정점을
    // 썼거나 모양의 해시가 그대로인 것만 된다(RYD27, RYD31).
    bool IsCurrent(uint32 slot) const noexcept;

    // 빌드한 칸의 내용을 믿을 수 없다. 다시 빌드한다.
    void MarkLost(uint32 slot) noexcept;

    // 장치가 빌드하지 못하는 메시다.
    void MarkUnusable(uint32 slot) noexcept;

    // GPU 자원을 잃었다. 모두 다시 빌드한다. Unusable은 그대로다.
    void ResetBuilds() noexcept;

    // 지운 메시의 칸을 놓는다. 모르는 메시면 무동작이다.
    void RemoveMesh(RenderMeshId id) noexcept;

    // 모두 놓는다.
    void Clear() noexcept;

    // 칸 수(Free 칸을 포함한 번호 상한)와 칸이다.
    uint32 SlotCount() const noexcept {
        return static_cast<uint32>(slots_.Size());
    }

    const RayGeometry& Slot(uint32 slot) const noexcept {
        return slots_[slot];
    }

    // 삼각형 테이블의 버퍼에서 word(삼각형 하나의 자리) count개를 다른 테이블에 내준다(8.2.1절).
    // 오류: 가득 찼으면 CapacityExceeded, 할당 실패.
    Result<uint32> AllocateWords(uint32 count) noexcept {
        return triangles_.Allocate(count);
    }

    // AllocateWords가 준 구간을 돌려받는다. Clear는 이것을 놓지 않는다.
    void FreeWords(const ElementRange& range) noexcept {
        triangles_.Free(range.first, range.count);
    }

    // 삼각형 테이블이 가져야 하는 삼각형 수다. 내준 word도 센다.
    uint32 TriangleCapacity() const noexcept {
        return triangles_.Size();
    }

    // 이번 프레임에 빌드한 메시와 삼각형 수다.
    uint32 BuiltCount() const noexcept {
        return builtCount_;
    }

    uint32 BuiltTriangles() const noexcept {
        return builtTriangles_;
    }

    // 이번 프레임에 갱신한 움직이는 표면과 삼각형 수다.
    uint32 UpdatedCount() const noexcept {
        return updatedCount_;
    }

    uint64 UpdatedTriangles() const noexcept {
        return updatedTriangles_;
    }

private:
    Result<uint32> AcquireMesh(RenderMeshId id, const RenderMesh& mesh) noexcept;
    Result<uint32> Acquire(uint64 triangleCount, uint32 sectionCount) noexcept;
    bool Holds(const RayDeformedGeometryRef& ref) const noexcept;
    void RequestDeformedSlot(uint32 slot, uint32 row, uint32 gpuRow, uint64 frame) noexcept;
    Result<void> ReserveLists() noexcept;
    void List(uint32 slot) noexcept;
    void Release(uint32 slot) noexcept;

    Array<RayGeometry> slots_;
    Array<uint32> freeSlots_;
    // 메시 index → 칸이다(없으면 NoRayGeometry).
    Array<uint32> slotOfMesh_;
    Array<uint32> pending_;
    Array<uint32> updates_;
    ElementRangeAllocator triangles_;
    uint64 nextSerial_ = 1;
    uint64 frame_ = 0;
    uint32 budget_ = 0;
    uint32 builtCount_ = 0;
    uint32 builtTriangles_ = 0;
    uint32 updatedCount_ = 0;
    uint64 updatedTriangles_ = 0;
    // BeginRequests의 번호와, 칸마다 마지막으로 목록에 넣은 번호다.
    uint64 request_ = 0;
    Array<uint64> listedRequest_;
    bool fullReported_ = false;
};

} // namespace rocks::render
