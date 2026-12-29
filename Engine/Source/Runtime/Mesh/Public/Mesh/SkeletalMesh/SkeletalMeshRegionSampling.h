#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Mesh/Common/MeshAliasTableData.h>
#include <Meta/Annotations.h>

namespace rocks {

// 쿠킹한 표본 영역 하나다(UE FSkeletalMeshSamplingRegionBuiltData — Docs/Design/Plume/
// 09-DataPorts/09.21.7-Pu8g4Foundation.ko.md). 메시 samplingRegions와 같은 차례다. 쿠킹이 원본
// LOD를 렌더 LOD 번호로 옮겨 lod에 두고, 그때 그 LOD 삼각형 수를 lodTriangleCount에 둔다(쓰는 쪽이
// 정점 창과 대조한다). LOD를 찾지 못한 영역은 lod −1이고 나머지가 빈다.
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct SkeletalMeshRegionSampling {
    ROCKS_GENERATED_BODY()

    explicit SkeletalMeshRegionSampling(Allocator& allocator) noexcept
        : triangles(allocator), vertices(allocator), areaWeighted(allocator) {
    }

    // 렌더 LOD 번호다(못 찾으면 −1).
    ROCKS_PROPERTY() int32 lod = -1;
    // 쿠킹 때 그 LOD의 삼각형 수다.
    ROCKS_PROPERTY() uint32 lodTriangleCount = 0;
    // 영역 삼각형 번호(오름차순 — index 위치 / 3)다.
    ROCKS_PROPERTY() Array<int32> triangles;
    // 영역 정점 번호(오름차순)다.
    ROCKS_PROPERTY() Array<int32> vertices;
    // triangles와 같은 차례의 면적 가중 표다(영역 flag가 참일 때만 비지 않는다).
    ROCKS_PROPERTY() MeshAliasTableData areaWeighted;
};

} // namespace rocks
