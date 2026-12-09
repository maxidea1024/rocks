#pragma once

#include <MeshTools/StaticMeshImport.h>
#include <AnimationTools/SkeletonImport.h>
#include <Core/Containers/HashMap.h>

namespace rocks::mesh_import {

// 임포트 한 번의 정점·코너와 중복 제거한 변을 소유한다. allocator는 메시보다 오래 살아야 한다.
struct ROCKS_MESHTOOLS_API InterchangeMesh {
    explicit InterchangeMesh(Allocator& allocator) noexcept
        : boneNames(allocator), bones(allocator), source(allocator), edges(allocator) {
    }

    // 스킨 경로에서는 본 이름과 기준 자세를 원본 문서 해제 뒤까지 소유한다.
    Array<String> boneNames;
    Array<SkeletonImportBone> bones;
    bool skinned = false;
    Result<void> AddBone(StringView name, int32 parent, const Mat4d& local) noexcept;
    Result<void> SetWeights(uint32 vertex, Span<const uint32> joints,
                            Span<const float> weights) noexcept;

    bool discardedAttributes = false;
    bool missingNormals = false;
    MeshSource source;
    HashMap<uint64, uint32> edges;
    Result<void> Triangle(uint32 a, uint32 b, uint32 c) noexcept;
};

// 원본의 행벡터 좌표를 엔진 축과 cm 단위로 옮기는 기저 행렬이다.
ROCKS_MESHTOOLS_API Mat4d InterchangeBasis(bool zUp, double centimeters) noexcept;

using MeshReader = Result<void> (*)(Span<const AssetImportSource>, InterchangeMesh&) noexcept;

// 소유 스레드에서 원본을 읽은 뒤 주 출력에 LOD 0을 저장한다. 실패 처리는 에셋 서비스가 맡는다.
ROCKS_MESHTOOLS_API Result<void> ImportInterchange(AssetImportContext& context, TypeId type,
                                                   MeshReader read) noexcept;

} // namespace rocks::mesh_import
