#pragma once

#include <AssetCooker/CookProcessor.h>
#include <AssetNugget/NuggetKey.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

// 조립 메시를 쿠킹하면서 부품으로 쓰는 스킨 메시의 LOD 0을 만든다(Docs/Design/Polyte 11.6.1절).
namespace rocks::mesh_cook {

// 부품으로 쓰는 스킨 메시의 쿠킹 입력이다. mesh가 null이면 만들 원본이 없다.
struct ReferencedSkeletalMeshInput {
    ObjectHandle mesh{};
    ObjectHandle package{};
    AssetId asset{};
    PackageBulkSource* bulk = nullptr;
    // 만들 원본 LOD다.
    uint32 sourceLod = 0;
    // 만드는 결과를 바꾸는 값의 키다.
    ContentHash key{};
};

// target의 가장 고운 LOD를 고르고 키를 만든다. 그 메시도 조립 메시면 바탕만 본다(붙임은
// CollectMeshAssembly가 편다). 패키지를 열 수 있으므로 메시를 빌린 채 부르지 않는다.
//
// 오류(진단은 context.failure, related는 target의 패키지): 열 수 없는 패키지 MissingDependency,
// 원본 LOD가 너무 많음 InvalidSetting, 틀린 본 계층 InvalidSkeletonData, LOD 설정 에셋과 굽는
// pose의 오류, Registry·할당 오류.
Result<void> ResolveReferencedSkeletalMesh(CookContext& context, NamePool& names,
                                           ObjectHandle target,
                                           ReferencedSkeletalMeshInput& out) noexcept;

// 고른 LOD의 모양을 만든다. 축소와 뺀 본까지 쿠킹한 LOD와 같고 본의 영향과 morph는 버린다. 섹션의
// materialIndex는 LOD의 머티리얼 맵까지 따른다. 오류: 원본 로드 InvalidSource, 빌드의 진단 코드,
// ResolveReferencedSkeletalMesh의 오류.
Result<void> BuildReferencedSkeletalMesh(CookContext& context, NamePool& names,
                                         const ReferencedSkeletalMeshInput& target,
                                         StaticMeshBuildResult& out) noexcept;

} // namespace rocks::mesh_cook
