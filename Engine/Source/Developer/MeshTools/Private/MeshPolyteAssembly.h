#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Mesh/Common/VirtualGeometrySettings.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <PolyteBuild/PolyteAttachment.h>
#include <PolyteBuild/PolyteHeightMap.h>

#include "MeshPolyteBuild.h"

// 조립 메시의 계층과 대체 메시, 펼친 메시를 만든다(Docs/Design/Polyte 11.3절·11.7절).
namespace rocks::mesh_cook {

// 대체 메시와 펼친 메시의 삼각형 상한이다. 붙임이 수천 개면 다 편 원본은 수천만 개다.
inline constexpr uint32 MeshAssemblyMaxTriangles = 2'000'000;

// 펼친 메시의 상대 오차다. 거리장의 칸은 이보다 훨씬 크다.
inline constexpr float MeshAssemblyExpandedError = 0.1f;

// 부품 하나의 모양이다.
struct MeshAssemblyPartShape {
    // 빌드 결과다(변위를 굽는 부품이면 민 것). 삼각형이 없어도 된다.
    const StaticMeshBuildResult* mesh = nullptr;
    // 부품의 머티리얼 슬롯 번호마다의 조립 메시 슬롯 번호다. 범위를 넘는 슬롯은 0번이 된다.
    Span<const uint32> slots;
};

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
Result<void> BuildAssemblyMeshPolyte(const MeshAssemblyShapeInput& input,
                                     const VirtualGeometrySettings& settings,
                                     WorkerScheduler* scheduler, Allocator* scratch,
                                     MeshPolyteBuild& out,
                                     StaticMeshBuildResult& expanded) noexcept;

} // namespace rocks::mesh_cook
