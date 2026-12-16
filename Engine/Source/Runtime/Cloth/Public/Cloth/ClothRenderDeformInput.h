#pragma once

#include <Base/Types.h>
#include <Cloth/ClothRenderVertex.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Mesh/SkeletalMesh/Clothing/ClothRenderMapping.h>
#include <Mesh/SkeletalMesh/SkinnedClothSection.h>

// 천 결과를 렌더 정점에 얹는 CPU 참조의 입력이다(Docs/Design/ClothSimulation 14.2절).
//
// 사용 예(천 섹션 하나):
//   ClothRenderDeformInput input;
//   input.mappings = sectionMappings;           // 정점 × influenceCount
//   input.influenceCount = section.influenceCount;
//   input.simPositions = result.positions.View();
//   input.simNormals = result.normals.View();
//   input.clothToLocal = result.componentRelativeTransform;
//   input.worldScale = componentToWorld.scale;
//   input.blendWeight = update.blendWeight;
//   input.skinned = skinnedVertices;
//
// 수명: Span이 가리키는 배열은 ApplyClothToRenderVertices가 끝날 때까지 살아 있어야 한다.
namespace rocks {

struct ClothRenderDeformInput {
    // 정점마다 influenceCount개 매핑이다(정점 순, 정점 안은 영향 순 — SkinnedClothSection).
    Span<const ClothRenderMapping> mappings;
    // ClothRenderInfluencesSingle 또는 ClothRenderInfluencesMultiple이다.
    uint32 influenceCount = ClothRenderInfluencesSingle;
    // 천 결과의 입자 위치·법선이다(출력 공간 — ClothSimResult).
    Span<const Vec3> simPositions;
    Span<const Vec3> simNormals;
    // 천 공간 → 컴포넌트다(ClothSimResult::componentRelativeTransform — UE ClothToLocal).
    Transform clothToLocal;
    // 컴포넌트 월드 scale이다(성분마다 절댓값을 쓴다 — UE WorldScale, mirrored면 법선이 이미
    // 뒤집혀 있다).
    Vec3d worldScale = Vec3d(1.0, 1.0, 1.0);
    // 천 섞기 무게다(1 = 천만 — ClothSimulationUpdate::blendWeight).
    float blendWeight = 1.0f;
    // 렌더 정점의 skin 결과(컴포넌트 공간)다.
    Span<const ClothRenderVertex> skinned;
};

} // namespace rocks
