#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Mesh/Common/MeshAliasTableData.h>
#include <Meta/Annotations.h>

// 정적 메시 쿠킹 LOD 하나의 면적 가중 표본 표다(Docs/Design/Plume/09-DataPorts/
// 09.20.8-Pu8g3SampleTables.ko.md, UE FStaticMeshAreaWeightedSectionSampler·
// FStaticMeshSectionAreaWeightedTriangleSampler — StaticMeshResources.h). 메시의
// supportUniformlyDistributedSampling이 참일 때 쿠킹이 만든다(실행 중에는 만들지 않는다).
namespace rocks {

// 섹션을 넓이로 고르고(sections), 그 섹션 안 삼각형을 넓이로 고른다(sectionTriangles[섹션]).
// 삼각형 표의 원소 i는 섹션 firstIndex / 3 + i번 삼각형이다. 삼각형 넓이는 |e1 × e2| / 2(e1 = p1 −
// p0, e2 = p2 − p0, float 위치 — UE와 같다), 섹션 가중치는 그 섹션 삼각형 표의 합이다.
//
// 표가 없으면 sectionTriangles가 비고 sections도 빈 표다(플래그 거짓, 장치 없는 프로파일, 표가
// 생기기 전 쿠킹). 있으면 sectionTriangles 수와 sections 원소 수가 LOD 섹션 수이고, 삼각형 표 원소
// 수가 섹션 삼각형 수다(로드 검증 ValidateStaticMeshRenderData).
//
// 사용 예(섹션 고른 뒤 삼각형):
//   const MeshAliasTableData& sections = sampling.sections;
//   const int32 section = math::PickWeightedAlias(sections.probabilities.View(),
//                                                 sections.aliases.View(), r0, r1);
//   const MeshAliasTableData& triangles = sampling.sectionTriangles[section];
//   const int32 triangle = math::PickWeightedAlias(triangles.probabilities.View(),
//                                                  triangles.aliases.View(), r2, r3);
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct StaticMeshAreaSampling {
    ROCKS_GENERATED_BODY()

    explicit StaticMeshAreaSampling(Allocator& allocator) noexcept
        : sections(allocator), sectionTriangles(allocator) {
    }

    // 표가 있는가.
    bool HasTables() const noexcept {
        return !sectionTriangles.IsEmpty();
    }

    ROCKS_PROPERTY() MeshAliasTableData sections;
    ROCKS_PROPERTY() Array<MeshAliasTableData> sectionTriangles;
};

} // namespace rocks
