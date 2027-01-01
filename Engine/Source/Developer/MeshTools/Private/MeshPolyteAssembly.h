#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Mesh/Common/VirtualGeometrySettings.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <PolyteBuild/PolyteAttachment.h>
#include <PolyteBuild/PolyteHeightMap.h>

#include "MeshAssemblyHierarchy.h"
#include "MeshPolyteBuild.h"

// 정적 조립 메시의 계층과 대체 메시, 펼친 메시를 만든다(Docs/Design/Polyte 11.3절·11.7절).
namespace rocks::mesh_cook {

struct MeshAssemblyShapeInput {
    // 바탕 메시다. 삼각형이 없어도 된다.
    const StaticMeshBuildResult* mesh = nullptr;
    Span<const MeshAssemblyPartShape> parts;
    Span<const PolyteAttachment> attachments;
    // 바탕 메시만 미는 높이 그림이다(BuildStaticMeshPolyte의 것과 같다).
    Span<const PolyteHeightMap* const> heightMaps;
    uint32 maxTriangles = MeshAssemblyMaxTriangles;
};

// 조립 메시를 빌드한다. 같은 입력이면 결과가 bit까지 같다.
//
// expanded는 LOD 0을 대신하는 펼친 메시다: 거리장, 카드, 정밀 충돌, 뒤 LOD, UV 밀도가 이것을 쓴다.
// bounds는 줄이기 전의 바탕과 붙임을 모두 감싼다. 섹션은 바탕의 섹션 뒤에, 부품만 쓰는 슬롯마다
// 하나씩 있다. 이미 같은 슬롯을 쓰는 섹션이 있으면 그 가운데 첫 섹션에 든다. out.fallback의 섹션도
// 같다.
//
// out.issue가 TooManyMaterials나 Empty면 expanded가 비고, 나머지면 계층만 없고 expanded는 쓸 수
// 있다. voxel을 켠 설정이면 voxel을 끈 계층을 하나 더 만들어 out.fallback과 expanded를 얻는다.
// out.displaced는 늘 거짓이다: 민 모양은 expanded에 들어 있다.
//
// 오류: 틀린 붙임(IsPolyteAttachmentValid)이나 범위 밖 부품 번호, BuildStaticMeshPolyte의 오류.
ROCKS_MESHTOOLS_API Result<void> BuildAssemblyMeshPolyte(const MeshAssemblyShapeInput& input,
                                                         const VirtualGeometrySettings& settings,
                                                         WorkerScheduler* scheduler,
                                                         Allocator* scratch, MeshPolyteBuild& out,
                                                         StaticMeshBuildResult& expanded) noexcept;

// 펼친 메시만 만든다. voxel을 끈 계층 하나만 만들므로 인코딩과 대체 메시가 없다. expanded는
// BuildAssemblyMeshPolyte의 것과 bit까지 같다. 돌려준 값이 TooManyMaterials나 Empty면 expanded가
// 비고, 그 밖에는 늘 None이다. voxel을 켠 메시는 voxel 계층을 보지 않는다. scheduler가 있으면
// scratch는 여러 스레드가 함께 쓸 수 있어야 한다. 오류는 BuildAssemblyMeshPolyte와 같다.
Result<PolyteCookIssue> ExpandAssemblyMesh(const MeshAssemblyShapeInput& input,
                                           const VirtualGeometrySettings& settings,
                                           WorkerScheduler* scheduler, Allocator& scratch,
                                           StaticMeshBuildResult& expanded) noexcept;

} // namespace rocks::mesh_cook
