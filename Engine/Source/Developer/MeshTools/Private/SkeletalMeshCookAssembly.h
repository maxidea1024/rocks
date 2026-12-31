#pragma once

#include <Animation/BoneHierarchy.h>
#include <AssetCooker/CookProcessor.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Mesh/Common/VirtualGeometrySettings.h>
#include <MeshTools/SkinnedMeshBuilder.h>

#include "MeshAssemblyCollect.h"
#include "MeshPolyteBuild.h"
#include "SkeletalMeshLodBuild.h"
#include "SkinnedMeshPolyteAssembly.h"

// 스킨 조립 메시의 쿠킹이다(Docs/Design/Polyte 11.6절).
namespace rocks::mesh_cook {

// 쿠킹 LOD 0을 만들며 얻은 것이다. Polyte를 만들 때 다시 쓴다.
struct SkeletalMeshAssemblyBuild {
    explicit SkeletalMeshAssemblyBuild(Allocator& allocator) noexcept
        : parts(allocator), mesh(allocator) {
    }

    MeshAssemblyParts parts;
    SkinnedAssembly mesh;
};

struct SkeletalMeshAssemblyArgs {
    // CollectMeshAssembly의 결과다. 비어 있지 않다.
    const MeshAssemblyInput* assembly = nullptr;
    const BoneHierarchy* bones = nullptr;
    // 쿠킹 LOD 0의 계획이다. 뺀 본과 굽는 pose를 본다.
    const SkeletalLodPlan* plan = nullptr;
    const VirtualGeometrySettings* settings = nullptr;
    // BuildSkeletalLod가 만든 바탕의 LOD 0이다.
    const SkinnedMeshBuildResult* base = nullptr;
};

// 부품을 빌드해 바탕의 LOD 0에 붙인다. build와 lods는 새로 만든 것이어야 하고 build는 assembly보다
// 먼저 없어져야 한다. 삼각형 상한 때문에 부품을 더 줄였으면 로그로 알린다.
//
// 오류(진단은 context.failure): BuildMeshAssemblyParts의 오류, 한 cluster에 머티리얼이 지나치게
// 많으면 PolyteTooManyMaterials, 굽는 pose가 붙임을 쓸 수 없게 만들면 InvalidSetting, 할당 실패.
Result<void> BuildSkeletalMeshAssembly(CookContext& context, NamePool& names,
                                       const SkeletalMeshAssemblyArgs& args,
                                       SkeletalMeshAssemblyBuild& build,
                                       SkinnedAssemblyLods& lods) noexcept;

// 바탕과 부품의 계층을 만든다. expanded는 BuildSkeletalMeshAssembly의 lods.expanded다. 오류(진단은
// context.failure): 할당 실패.
Result<void> BuildSkeletalMeshAssemblyPolyte(CookContext& context,
                                             const MeshAssemblyInput& assembly,
                                             const SkeletalMeshAssemblyBuild& build,
                                             const SkinnedMeshBuildResult& expanded,
                                             const VirtualGeometrySettings& settings,
                                             MeshPolyteBuild& out) noexcept;

} // namespace rocks::mesh_cook
