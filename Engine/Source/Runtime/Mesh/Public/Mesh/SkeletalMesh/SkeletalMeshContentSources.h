#pragma once

#include <Core/Memory/Allocator.h>
#include <Mesh/Common/MeshLodImportFile.h>
#include <Mesh/SkeletalMesh/SkeletalMeshContent.h>
#include <Meta/Annotations.h>

namespace rocks {

// 스킨 메시의 형상과 스킨 가중치를 따로 읽은 파일의 기록이다(Docs/Design/MeshEditor 11장 MXD22,
// UE의 원본 파일 "Geometry"·"Skinning Weights"). 빈 칸은 기본 원본(메시의 임포트 기록)을 쓴다는
// 뜻이다. 둘 다 비면 내용을 따로 읽은 적이 없다. 쿠킹 키에 넣지 않는다.
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct SkeletalMeshContentSources {
    ROCKS_GENERATED_BODY()

    explicit SkeletalMeshContentSources(Allocator& allocator) noexcept
        : geometry(allocator), skinWeights(allocator) {
    }

    // 형상만 읽은 파일이다.
    ROCKS_PROPERTY() MeshLodImportFile geometry;
    // 본과 가중치만 읽은 파일이다.
    ROCKS_PROPERTY() MeshLodImportFile skinWeights;
    // 마지막으로 읽은 내용이다(UE LastSkeletalMeshImportContentType). 파일을 고르지 않는
    // 재임포트가 이 내용을 다시 읽는다.
    ROCKS_PROPERTY() SkeletalMeshContent last = SkeletalMeshContent::All;
};

} // namespace rocks
