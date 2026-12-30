#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSamplingBoneFilter.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSamplingMaterialFilter.h>
#include <Meta/Annotations.h>

namespace rocks {

// 스킨 메시의 이름 붙은 표본 영역이다(UE FSkeletalMeshSamplingRegion — Docs/Design/Plume/
// 09-DataPorts/09.21.7-Pu8g4Foundation.ko.md). 쿠킹이 영역마다 삼각형·정점 목록과 (켜면) 면적
// 표를 만든다(SkeletalMeshRegionSampling). Plume SkeletalMesh 포트가 이름으로 고른다.
//
// 사용 예(손 LOD 1에 면적 가중 영역):
//   SkeletalMeshSamplingRegion region(allocator);
//   region.name = names.Intern("Hands");
//   region.lodIndex = 1;
//   region.supportUniformlyDistributedSampling = true;
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct SkeletalMeshSamplingRegion {
    ROCKS_GENERATED_BODY()

    explicit SkeletalMeshSamplingRegion([[maybe_unused]] Allocator& allocator) noexcept
#if ROCKS_WITH_EDITOR_DATA
        : materialFilters(allocator), boneFilters(allocator)
#endif
    {
    }

    ROCKS_PROPERTY(Edit, Category = "Region",
                   Help = "Name of this region that users will reference.")
    Name name;
    // 영역을 만들 원본 LOD다(−1이면 마지막 LOD — UE LODIndex 기본 INDEX_NONE). 쿠킹이 렌더 LOD
    // 번호로 옮긴다.
    ROCKS_PROPERTY(Edit, Category = "Region", DisplayName = "LOD Index",
                   Help = "The LOD of the mesh that this region applies to.")
    int32 lodIndex = -1;
    ROCKS_PROPERTY(Edit, Category = "Region",
                   Help = "Mesh supports uniformly distributed sampling in constant time. Memory "
                          "cost is 8 bytes per triangle.")
    bool supportUniformlyDistributedSampling = false;
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(Edit, EditorOnly, Category = "Region",
                   Help = "Filters to determine which triangles to include in this region based "
                          "on material.")
    Array<SkeletalMeshSamplingMaterialFilter> materialFilters;
    ROCKS_PROPERTY(Edit, EditorOnly, Category = "Region",
                   Help = "Filters to determine which triangles and bones to include in this "
                          "region based on bone.")
    Array<SkeletalMeshSamplingBoneFilter> boneFilters;
#endif
};

} // namespace rocks
