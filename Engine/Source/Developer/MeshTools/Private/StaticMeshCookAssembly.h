#pragma once

#include <AssetCooker/CookProcessor.h>
#include <AssetNugget/NuggetKey.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Mesh/Common/VirtualGeometrySettings.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <PolyteBuild/PolyteAttachment.h>

#include "MeshDisplacementInput.h"
#include "MeshPolyteBuild.h"
#include "StaticMeshCookReference.h"

// 조립 메시의 쿠킹 입력이다: StaticMesh::assembly를 읽어 펴고 부품을 빌드한다(Docs/Design/Polyte
// 11.2절·11.3.1절·11.7절).
namespace rocks::mesh_cook {

// 부품 하나다. 같은 메시라도 머티리얼 대응이 다르면 따로 있다.
struct MeshAssemblyPartInput {
    explicit MeshAssemblyPartInput(Allocator& allocator) noexcept
        : displacement(allocator), slots(allocator) {
    }

    // 쿠킹하는 메시의 부품 번호다(경고에 쓴다). 편 부품이면 그것을 품은 부품의 것이다.
    uint32 part = 0;
    ReferencedMeshInput mesh;
    // 부품 메시의 설정이다. 변위를 굽는 데만 쓴다.
    VirtualGeometrySettings settings;
    Array<MeshDisplacementSource> displacement;
    // 부품의 슬롯 번호마다의 쿠킹하는 메시 슬롯 번호다.
    Array<uint32> slots;
    // 부품의 슬롯 이름이다(섹션이 어느 슬롯을 쓰는지를 정한다).
    ContentHash slotNames{};
};

// 편 조립 메시다. 부품이 조립 메시였으면 그 바탕과 붙임이 여기 있다.
struct MeshAssemblyInput {
    explicit MeshAssemblyInput(Allocator& allocator) noexcept
        : parts(allocator), attachments(allocator) {
    }

    // 참이면 조립 메시가 아니다.
    bool IsEmpty() const noexcept {
        return attachments.IsEmpty();
    }

    Array<MeshAssemblyPartInput> parts;
    Array<PolyteAttachment> attachments;
};

// 붙임의 변환으로 쓸 수 있는지다: 유한하고, 부피가 0이 아니고, 너무 크지 않다.
bool IsMeshAssemblyTransformValid(const Transform& transform) noexcept;

// mesh의 assembly를 읽어 편다. 붙임이 없으면 out이 빈다. 의존 패키지를 열 수 있으므로 메시를 빌린
// 채 부르지 않는다.
//
// 오류(진단은 context.failure, 까닭은 로그, related는 값을 가진 메시나 부품의 패키지): 11.2절의
// 틀린 값은 InvalidSetting, 열 수 없는 부품은 MissingDependency, 원본이 없는 부품은 InvalidSource,
// 부품의 변위는 CollectMeshDisplacement의 오류, 할당 실패.
Result<void> CollectMeshAssembly(CookContext& context, NamePool& names, Name profileName,
                                 ObjectHandle mesh, MeshAssemblyInput& out) noexcept;

// 결과를 바꾸는 값을 키에 적는다. 비었으면 아무것도 적지 않는다.
void WriteMeshAssemblyKey(NuggetKeyWriter& writer, const MeshAssemblyInput& assembly) noexcept;

// 부품을 빌드하고 계층, 대체 메시, 펼친 메시를 만든다. mesh는 바탕의 빌드 결과(정점 순서를 바꾸기
// 전)이고 displacement는 바탕의 것이다. 결과는 BuildAssemblyMeshPolyte와 같고 out.unmergedParts의
// 번호는 쿠킹하는 메시의 것이다. 계약: assembly가 비지 않았다.
//
// 오류(진단은 context.failure): CheckPolyteSettings와 높이 그림의 오류, 부품을 빌드하는
// 오류(BuildReferencedLod), 한 cluster에 섹션이 지나치게 많이 모임 PolyteTooManyMaterials(부품 없는
// 그림을 남기지 않는다), 할당 실패.
Result<void> BuildStaticMeshAssembly(CookContext& context, NamePool& names,
                                     const StaticMeshBuildResult& mesh,
                                     const VirtualGeometrySettings& settings,
                                     Span<const MeshDisplacementSource> displacement,
                                     const MeshAssemblyInput& assembly, MeshPolyteBuild& out,
                                     StaticMeshBuildResult& expanded) noexcept;

} // namespace rocks::mesh_cook
