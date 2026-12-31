#pragma once

#include <Animation/BoneHierarchy.h>
#include <Core/Containers/Span.h>
#include <Core/Text/NamePool.h>
#include <Mesh/SkeletalMesh/SkeletalMeshRenderData.h>
#include <MeshTools/SkinnedMeshBuilder.h>

#include "MeshCookPolyte.h"
#include "SkeletalMeshCookAssembly.h"
#include "SkeletalMeshLodBuild.h"

// 스킨 메시 쿠킹의 Polyte 단계다(Docs/Design/Polyte 8.4절).
namespace rocks::mesh_cook {

// 단계 입력이다. 값은 모두 쿠킹 LOD 0의 것이다.
struct SkinnedPolyteCookInput {
    ObjectHandle mesh{};
    uint32 sourceLod = 0;
    VirtualGeometrySettings settings;
    // 이 메시만의 키다. null이면 너겟을 쓰지 않는다.
    const ContentHash* key = nullptr;
    // 이미 만든 빌드 결과다. null이면 필요할 때 원본을 다시 읽어 만든다. 아래 셋은 그때 쓴다.
    const SkinnedMeshBuildResult* built = nullptr;
    const BoneHierarchy* bones = nullptr;
    // 자기 원본에서 만드는 계획이다(가장 앞의 쿠킹 LOD는 앞 LOD를 줄이지 않는다).
    const SkeletalLodPlan* plan = nullptr;
    Span<const MeshBuildSectionInfo> sections;
    Span<const StringView> slotNames;
    // 쿠킹한 LOD다. 섹션과 boneMap의 수, morph target과 천이 있는지를 본다.
    const SkinnedRenderLod* lod = nullptr;
    // 조립 메시면 그 부품과 붙임이다(Docs/Design/Polyte 11.6절). 아니면 null이다. 이때 built는
    // BuildSkeletalMeshAssembly의 expanded이고 assemblyBuild는 built가 있을 때만 있다.
    const MeshAssemblyInput* assembly = nullptr;
    const SkeletalMeshAssemblyBuild* assemblyBuild = nullptr;
};

// Polyte를 만들 수 있는 메시인지다. morph target이나 천이 있으면 보통 메시로 그리고 까닭을 로그로
// 알린다(Docs/Design/Polyte 8.1절).
bool CanCookSkinnedMeshPolyte(const CookContext& context, const SkinnedRenderLod& lod) noexcept;

// 이 메시의 Polyte를 너겟에서 찾거나 만든다. 켜지 않았거나 만들 수 없는 메시면 out이 비고
// 성공이다. builds는 만든 횟수다. 오류(진단은 context.failure): FindOrBuildPolyte의 오류, LOD 0을
// 다시 만들 때 원본 로드 InvalidSource와 빌드의 진단 코드, 조립 메시면 BuildSkeletalMeshAssembly의
// 오류.
Result<void> CookSkinnedMeshPolyte(CookContext& context, NamePool& names,
                                   const SkinnedPolyteCookInput& input, CookedPolyte& out,
                                   uint64& builds) noexcept;

} // namespace rocks::mesh_cook
