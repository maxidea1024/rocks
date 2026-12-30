#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <Renderer/ElementRangeAllocator.h>
#include <Renderer/RayGeometryCache.h>
#include <Renderer/RayHitBins.h>
#include <Renderer/RayOpacityCache.h>
#include <Renderer/RaySceneRecords.h>
#include <Renderer/RaySceneTerrain.h>
#include <Renderer/RaySceneTypes.h>
#include <Renderer/RenderMeshPrepareRequest.h>
#include <ShaderCore/ShaderParameterTypes.h>

namespace rocks::render {

struct RayCullingView;
struct RaySceneSettings;
class GpuScene;
class RenderMaterialTable;
class RenderMeshTable;
class RenderScene;
struct RenderMesh;

// 인스턴스의 정점을 어디서 얻는가다(4.7절).
enum class RaySurfaceKind : uint8 {
    // 장면에 넣지 않는다.
    None,
    // 메시의 BLAS를 나눠 쓴다.
    Shared,
    // 자기 BLAS에 정점을 쓴다. 모양이 그대로인 스플라인 메시가 아니면 프레임마다 다시 쓴다.
    Deformed
};

// 행의 정점을 어디서 얻을지 정한다. 구획 기록이 행마다 하나라서 view마다 다르게 정하지 않는다.
ROCKS_RENDERER_API RaySurfaceKind RaySurfaceOf(const RenderScene& scene, uint32 row,
                                               Span<const RaySceneViewDesc> views,
                                               const RaySceneSettings& settings) noexcept;

struct RaySceneViewInstances {
    ViewId view;
    Vec3d origin;
    // RaySceneInstances::Candidates의 구간이다.
    ElementRange candidates;
    // 거리와 크기로 뺀 인스턴스 수다.
    uint32 culled = 0;
    // 광선에 보이는 반투명한 구획, 물의 구획, 표면 아래로 빛이 드나드는 구획이 있다.
    bool translucents = false;
    bool waters = false;
    bool subsurfaces = false;
    // 이 view의 광선이 보는 불투명도 테이블의 내용의 지문이다. ApplyOpacity가 적는다. 테이블을 다른
    // 텍스처 mip이나 다른 모양으로 다시 구하면 바뀐다. 처음 다 구한 것은 구획 기록이 알린다.
    uint64 opacityContents = 0;
};

// 장면 하나의 광선 추적 인스턴스와 구획 테이블이다(Docs/Design/RayScene 4.2·4.3절, UE
// RayTracingInstanceCulling·RayTracingInstanceMask). 정적 메시와 skinned 메시, 스플라인 메시 행과
// 인스턴스 묶음의 자리를 넣는다(4.9·4.10절). 지형은 RaySceneTerrain이 같은 테이블에 넣는다.
//
// 사용 예(장면 적용, GPU Scene 갱신 뒤):
//   instances.Update(scene, gpuScene, meshes, materials, geometries, opacity, views, settings,
//                    frame, &hitBins);
//   for (const RaySceneViewInstances& view : instances.Views()) { ... }
//   instances.ApplyOpacity(opacity);                               // GPU 쪽: 평가를 넣은 뒤
//   table.Update(instances.Records(), instances.DirtyRecords());   // GPU 쪽
//   instances.MarkUploaded();
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RaySceneInstances {
public:
    explicit RaySceneInstances(Allocator& allocator) noexcept;

    // view마다 인스턴스를 고르고 고른 것의 BLAS를 요청하고 구획 기록을 맞춘다. 부르기 전에
    // geometries와 opacity, hitBins의 BeginRequests를 부른다. hitBins가 있으면 고른 구획마다
    // 히트에서 평가할 묶음을 받아 기록에 적는다(null이면 적지 않는다). 오류: 할당 실패(다음
    // Update가 다시 맞춘다).
    Result<void> Update(const RenderScene& scene, const GpuScene& gpuScene,
                        const RenderMeshTable& meshes, const RenderMaterialTable& materials,
                        RayGeometryCache& geometries, RayOpacityCache& opacity,
                        Span<const RaySceneViewDesc> views, const RaySceneSettings& settings,
                        uint64 frame, RayHitBins* hitBins = nullptr) noexcept;

    // 메시를 바꾸기 전의 준비 요청을 판정하고, 새 메시에 필요한 BLAS와 불투명도 테이블을
    // 요청한다(Docs/Design/Renderer 53.14.8절). 지난 프레임까지 만든 것을 본다. 같은 인자로 부른
    // Update가 성공한 바로 뒤에 부른다. 할당 실패는 다음 판정이 다시 해 본다.
    void JudgeMeshPrepares(const RenderScene& scene, const RenderMeshTable& meshes,
                           const RenderMaterialTable& materials, RayGeometryCache& geometries,
                           RayOpacityCache& opacity, Span<const RaySceneViewDesc> views,
                           const RaySceneSettings& settings, uint64 frame,
                           Span<RenderMeshPrepareRequest> requests) noexcept;

    // 이번에 고른 BLAS나 불투명도 테이블 가운데 다음 프레임이 이어서 만들 것이 있는가다. 만들 수
    // 없는 것은 세지 않는다. RaySceneGpu가 적고, 바뀔 때만 그리는 화면을 이어서 그릴지 정할 때
    // 읽는다.
    bool IsUnfinished() const noexcept {
        return isUnfinished_;
    }

    void SetUnfinished(bool isUnfinished) noexcept {
        isUnfinished_ = isUnfinished;
    }

    // 이번 Update가 고른 마스크 구획과 투과 테이블을 요청한 반투명 구획의 기록에 테이블의 자리를
    // 적고, view마다 테이블 내용의 지문을 맞춘다. 오류: 할당 실패(기록은 그대로다).
    Result<void> ApplyOpacity(const RayOpacityCache& opacity) noexcept;

    Span<const RaySceneViewInstances> Views() const noexcept {
        return views_.View();
    }

    Span<const RayInstanceCandidate> Candidates() const noexcept {
        return candidates_.View();
    }

    // 구획 테이블이다(Shared/RaySceneLayout.h).
    Span<const shader::ShaderUint4> Records() const noexcept {
        return records_.Values();
    }

    // 올려야 하는 기록의 구간이다. MarkUploaded까지 쌓인다.
    Span<const ElementRange> DirtyRecords() const noexcept {
        return records_.DirtyRanges();
    }

    void MarkUploaded() noexcept {
        records_.MarkUploaded();
    }

private:
    // 행 하나의 기록이 만들어진 때의 상태다. 하나라도 다르면 다시 만든다.
    struct Row {
        uint32 generation = 0;
        uint32 flags = 0;
        uint64 materialStamp = 0;
        uint64 geometrySerial = 0;
        ElementRange records;
        RayInstanceTraits traits;
        // 움직이는 표면의 자기 BLAS와, 그것을 요청한 때의 generation이다.
        RayDeformedGeometryRef deformed;
        uint32 deformedGeneration = 0;
        // 구획의 flag(RayGeometry*)를 모두 합친 것이다.
        uint32 sectionFlags = 0;
        // 물의 구획을 넣었는가를 정한 값이다(pathTraced_).
        bool pathTraced = false;
        // 불투명도 테이블을 마지막으로 요청한 Update의 번호다.
        uint64 opacityUpdate = 0;
        // 묶음을 마지막으로 요청한 Update의 번호다.
        uint64 hitUpdate = 0;
        // 빌드된 BLAS로 어느 view의 장면에 마지막으로 넣은 Update의 번호와, 그때의 GPU Scene
        // 행이다(묶음이면 고른 첫 자리).
        uint64 tracedUpdate = 0;
        uint32 tracedGpuRow = 0;
    };

    Result<void> RefreshRow(const RenderScene& scene, const RenderMeshTable& meshes,
                            const RenderMaterialTable& materials, const RayGeometry& geometry,
                            uint32 row) noexcept;
    Result<void> PickRows(const RenderScene& scene, const GpuScene& gpuScene,
                          const RenderMesh& mesh, const RayCullingView& culling, uint32 row,
                          uint32& culled) noexcept;
    Result<uint32> RequestGeometry(const RenderScene& scene, RenderMeshId meshId,
                                   const RenderMesh& mesh, RayGeometryCache& geometries,
                                   RaySurfaceKind surface, const RayDeformShape& shape, uint32 row,
                                   uint32 gpuRow, uint64 frame) noexcept;
    Result<void> RequestOpacity(const RenderScene& scene, const RenderMeshTable& meshes,
                                const RenderMaterialTable& materials,
                                const RaySceneSettings& settings, RayOpacityCache& opacity,
                                uint32 row, uint32 gpuRow) noexcept;
    Result<void> RequestHits(const RenderScene& scene, const RenderMaterialTable& materials,
                             RayHitBins& hitBins, uint32 row) noexcept;
    bool ArePreparedSectionsReady(const RenderMesh& mesh, const RenderMaterialTable& materials,
                                  const RaySceneSettings& settings, RayOpacityCache& opacity,
                                  uint32 gpuRow, const RenderMeshPrepareRequest& request) noexcept;
    void UpdateOpacityContents(const RayOpacityCache& opacity) noexcept;
    void FreeRecords(Row& row) noexcept;

    Array<Row> rows_;
    Array<RaySceneViewInstances> views_;
    Array<RayInstanceCandidate> candidates_;
    RaySceneRecords records_;
    // 기록마다 그 구획이 받은 불투명도 테이블이다(테이블이 없으면 빈 값).
    Array<RayOpacityRef> opacityRefs_;
    // 기록마다 그 구획이 받은 묶음이다.
    Array<RayHitBinRef> hitRefs_;
    // 이번 Update가 고른, 테이블을 쓰는 구획이다(지형의 것도 든다).
    Array<RayMaskedRecord> maskedRecords_;
    // 지금 보는 행에서 고른 GPU Scene 행이다.
    Array<uint32> pickedRows_;
    uint64 update_ = 0;
    // 지금까지 본 메시 테이블의 RayOpacitySlot::texturesSerial 가운데 가장 큰 것이다.
    uint64 meshTexturesSerial_ = 0;
    // 이번 Update에 경로 추적 view가 있다. 반투명 구획의 머티리얼은 그때만 평가하고, 물의 구획은
    // 그때만 넣는다.
    bool pathTraced_ = false;
    bool isUnfinished_ = false;
    bool prepareTimeoutReported_ = false;
    RaySceneTerrain terrain_;
};

} // namespace rocks::render
