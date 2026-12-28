#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Result.h>
#include <RenderData/RenderMeshDesc.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/VoxelConeTracing.h>

// VoxelConeTracing voxel화가 갱신 페이지와 겹치는 삼각형 묶음만 그리게 고른다(Docs/Design/Renderer
// 36.7.2절 VC8b). 빼는 삼각형은 그 페이지·slice에서 모두 잘려 나가던 것이라 결과는 메시 전체를 그린
// 것과 같다. 묶음이 없는 메시는 section 전체를 묶음 하나로 본다.
//
// 사용 예(opacity — 페이지와 행마다):
//   Array<render::VoxelClusterHit> hits(allocator);
//   render::FindVoxelClusters(mesh, section, localToVoxel, hits);
// 사용 예(재질 — 갱신마다):
//   render::VoxelSlicePlan plan(allocator);
//   render::BuildVoxelSlicePlan(scene, meshes, settings, update, batches, rows, plan);
//   for (const render::VoxelSliceDraw& draw : plan.Tile(axis, slice)) { ... }
namespace rocks::render {

class RenderMeshTable;
class RenderScene;
struct RenderMesh;

// 낱개 행의 VoxelBatchInstance::slot이다.
inline constexpr uint32 NoVoxelBatchSlot = 0xFFFF'FFFFu;

// 그리기 묶음의 인스턴스 하나다: 장면 행과, 인스턴스 묶음(55.5절)이면 그 안의 자리다.
struct VoxelBatchInstance {
    uint32 row = 0;
    uint32 slot = NoVoxelBatchSlot;
};

// 인스턴스를 그리는 local → world 행렬이다.
ROCKS_RENDERER_API Mat4d VoxelInstanceLocalToWorld(const RenderScene& scene,
                                                   const VoxelBatchInstance& instance) noexcept;

// 페이지와 겹친 상자가 걸치는 slice다(축 x·y·z마다 처음과 마지막 voxel 층 — 0–15).
struct VoxelSliceRange {
    uint8 first[3] = {};
    uint8 last[3] = {};
};

// 페이지와 겹친 묶음 하나다. cluster는 section 안 번호다.
struct VoxelClusterHit {
    uint32 cluster = 0;
    VoxelSliceRange slices;
};

// local 상자를 페이지 brick voxel 공간으로 옮겨 brick([0, 16]³)과 겹치면 걸치는 slice를 준다.
// 셰이더의 float 오차를 덮도록 상자를 voxel 1/20과 padding(voxel)만큼 넓혀 본다. 겹치지 않으면
// false다.
ROCKS_RENDERER_API bool FindVoxelSlices(const VoxelLocalToVoxel& localToVoxel, const Vec3d& min,
                                        const Vec3d& max, VoxelSliceRange& out,
                                        double padding = 0.0) noexcept;

// section에서 페이지와 겹치는 묶음을 번호 순으로 out에 채운다(out을 먼저 비운다). mesh에 묶음이
// 있어야 한다. padding은 정점이 옮겨질 수 있는 거리(voxel — WPO)다. 오류: 할당 실패.
ROCKS_RENDERER_API Result<void> FindVoxelClusters(const RenderMesh& mesh, uint32 section,
                                                  const VoxelLocalToVoxel& localToVoxel,
                                                  Array<VoxelClusterHit>& out,
                                                  double padding = 0.0) noexcept;

// 재질 slice에서 행의 묶음 상자를 넓힐 거리(voxel)다. 위치를 바꾸지 않는 행은 0이고, 위치를
// 바꾸는데 최대 변위를 정하지 않은 머티리얼이 있으면 음수다(묶음을 고를 수 없다 — 전체를 그린다).
ROCKS_RENDERER_API double VoxelClusterPadding(const RenderScene& scene, uint32 row,
                                              double voxelSize) noexcept;

// slice 타일 하나의 그리기 하나다. 묶음 batch(BuildVoxelSlicePlan이 받은 목록 안 번호)의 인스턴스
// [instance, instance + instanceCount)를 plan.ranges의 [firstRange, 다음 rangeCount개) index
// 구간으로 그린다.
struct VoxelSliceDraw {
    uint32 batch = 0;
    uint32 instance = 0;
    uint32 instanceCount = 0;
    uint32 firstRange = 0;
    uint32 rangeCount = 0;
};

// 갱신 하나의 slice 타일(축 셋 × slice 16) 그리기 목록이다.
struct VoxelSlicePlan {
    static constexpr uint32 TileCount = VoxelMaterialAxisCount * VoxelBrickSize;

    explicit VoxelSlicePlan(Allocator& allocator) noexcept : ranges(allocator), draws(allocator) {
    }

    // 타일의 그리기다(없으면 비어 있다 — 그 타일은 그리지 않는다).
    Span<const VoxelSliceDraw> Tile(uint32 axis, uint32 slice) const noexcept {
        const uint32 tile = axis * VoxelBrickSize + slice;
        return draws.View().Slice(firstDraws[tile], firstDraws[tile + 1] - firstDraws[tile]);
    }

    Array<RenderMeshSection> ranges;
    Array<VoxelSliceDraw> draws;
    uint32 firstDraws[TileCount + 1] = {};
};

// 갱신 페이지의 재질 slice 그리기를 정한다. batches는 이 페이지 행의 BasePass 묶음이고, rows는
// 묶음의 인스턴스 목록과 나란한 인스턴스(batch.offset부터 batch.count개)다. 묶음이 여럿인
// section은 인스턴스마다 겹치는 구간만, 나머지와 위치를 바꾸는(WPO) 행의 section은 section 전체를
// 인스턴스로 묶어 그린다. 오류: rows가 묶음 범위보다 짧으면 InvalidArgument, 할당 실패.
ROCKS_RENDERER_API Result<void>
BuildVoxelSlicePlan(const RenderScene& scene, const RenderMeshTable& meshes,
                    const VoxelConeTracingSettings& settings, const VoxelPageUpdate& update,
                    Span<const InstanceBatch> batches, Span<const VoxelBatchInstance> rows,
                    VoxelSlicePlan& out) noexcept;

} // namespace rocks::render
