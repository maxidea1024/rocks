#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <Renderer/DirtyElementList.h>
#include <Renderer/ElementRangeAllocator.h>
#include <Renderer/RayGeometryCache.h>
#include <ShaderCore/ShaderParameterTypes.h>

namespace rocks::render {

struct RaySceneSettings;
class GpuScene;
class RenderMaterialTable;
class RenderMeshTable;
class RenderScene;
struct RenderMesh;

// 장면의 인스턴스 하나를 광선 추적에 넣는 방식이다(Docs/Design/RayScene 1.4절).
struct RayInstanceTraits {
    // RayMask*의 조합이다. 0이면 장면에 넣지 않는다.
    uint32 mask = 0;
    // 양면 머티리얼이 있어 면 가리기를 끈다.
    bool twoSided = false;
    // 셰이더가 후보마다 구획을 본다.
    bool forceNonOpaque = false;
};

// 인스턴스의 정점을 어디서 얻는가다(4.7절).
enum class RaySurfaceKind : uint8 {
    // 장면에 넣지 않는다.
    None,
    // 메시의 BLAS를 나눠 쓴다.
    Shared,
    // 자기 BLAS에 프레임마다 정점을 다시 쓴다.
    Deformed
};

// 광선 추적 장면을 만드는 view 하나다.
struct RaySceneViewDesc {
    ViewId view;
    Vec3d origin;
};

// 행의 정점을 어디서 얻을지 정한다. 구획 기록이 행마다 하나라서 view마다 다르게 정하지 않는다.
ROCKS_RENDERER_API RaySurfaceKind RaySurfaceOf(const RenderScene& scene, uint32 row,
                                               Span<const RaySceneViewDesc> views,
                                               const RaySceneSettings& settings) noexcept;

// view의 TLAS에 넣을 인스턴스 하나다. BLAS가 아직 없을 수 있다(GPU 쪽이 거른다).
struct RayInstanceCandidate {
    // RayGeometryCache의 칸이다.
    uint32 geometry = 0;
    // RayInstance의 idAndMask와 hitGroupOffsetAndFlags다.
    uint32 idAndMask = 0;
    uint32 hitGroupOffsetAndFlags = 0;
};

struct RaySceneViewInstances {
    ViewId view;
    Vec3d origin;
    // RaySceneInstances::Candidates의 구간이다.
    ElementRange candidates;
    // 거리와 크기로 뺀 인스턴스 수다.
    uint32 culled = 0;
};

// 장면 하나의 광선 추적 인스턴스와 구획 테이블이다(Docs/Design/RayScene 4.2·4.3절, UE
// RayTracingInstanceCulling·RayTracingInstanceMask). 정적 메시와 skinned 메시 행을 넣는다.
//
// 사용 예(장면 적용, GPU Scene 갱신 뒤):
//   instances.Update(scene, gpuScene, meshes, materials, geometries, views, settings, frame);
//   for (const RaySceneViewInstances& view : instances.Views()) { ... }
//   table.Update(instances.Records(), instances.DirtyRecords());   // GPU 쪽
//   instances.MarkUploaded();
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RaySceneInstances {
public:
    explicit RaySceneInstances(Allocator& allocator) noexcept;

    // view마다 인스턴스를 고르고 고른 것의 BLAS를 요청하고 구획 기록을 맞춘다. 부르기 전에
    // geometries.BeginRequests를 부른다. 오류: 할당 실패(다음 Update가 다시 맞춘다).
    Result<void> Update(const RenderScene& scene, const GpuScene& gpuScene,
                        const RenderMeshTable& meshes, const RenderMaterialTable& materials,
                        RayGeometryCache& geometries, Span<const RaySceneViewDesc> views,
                        const RaySceneSettings& settings, uint64 frame) noexcept;

    Span<const RaySceneViewInstances> Views() const noexcept {
        return views_.View();
    }

    Span<const RayInstanceCandidate> Candidates() const noexcept {
        return candidates_.View();
    }

    // 구획 테이블이다(Shared/RaySceneLayout.h).
    Span<const shader::ShaderUint4> Records() const noexcept {
        return records_.View();
    }

    // 올려야 하는 기록의 구간이다. MarkUploaded까지 쌓인다.
    Span<const ElementRange> DirtyRecords() const noexcept {
        return dirty_.Ranges();
    }

    void MarkUploaded() noexcept {
        dirty_.Clear();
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
    };

    Result<void> RefreshRow(const RenderScene& scene, const RenderMeshTable& meshes,
                            const RenderMaterialTable& materials, const RayGeometry& geometry,
                            uint32 row) noexcept;
    Result<uint32> RequestGeometry(const RenderScene& scene, RenderMeshId meshId,
                                   const RenderMesh& mesh, RayGeometryCache& geometries,
                                   RaySurfaceKind surface, uint32 row, uint32 gpuRow,
                                   uint64 frame) noexcept;
    void FreeRecords(Row& row) noexcept;

    Array<Row> rows_;
    Array<RaySceneViewInstances> views_;
    Array<RayInstanceCandidate> candidates_;
    Array<shader::ShaderUint4> records_;
    ElementRangeAllocator ranges_;
    DirtyElementList dirty_;
    bool fullReported_ = false;
};

} // namespace rocks::render
