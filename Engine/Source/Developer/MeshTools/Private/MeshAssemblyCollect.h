#pragma once

#include <AssetCooker/CookProcessor.h>
#include <AssetNugget/NuggetKey.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Mesh/Common/VirtualGeometrySettings.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <PolyteBuild/PolyteAttachment.h>

#include "MeshAssemblyHierarchy.h"
#include "MeshDisplacementInput.h"
#include "SkeletalMeshCookReference.h"
#include "StaticMeshCookReference.h"

// 조립 메시의 쿠킹 입력이다: StaticMesh와 SkeletalMesh의 assembly를 읽어 펴고 부품을
// 빌드한다(Docs/Design/Polyte 11.2절·11.3.1절·11.6.1절·11.7절).
namespace rocks::mesh_cook {

// 결과가 바뀌면 올린다(너겟 키와 설정 키). 펼친 메시의 오차와 삼각형 상한도 여기에 든다.
inline constexpr uint32 MeshAssemblyVersion = 1;

// 부품 하나다. 같은 메시라도 머티리얼 대응이 다르면 따로 있다.
struct MeshAssemblyPartInput {
    explicit MeshAssemblyPartInput(Allocator& allocator) noexcept
        : displacement(allocator), slots(allocator) {
    }

    // 부품의 메시와 그 패키지, 결과를 바꾸는 값의 키다.
    ObjectHandle Mesh() const noexcept {
        return skeletal ? skeletalMesh.mesh : staticMesh.mesh;
    }

    AssetId Asset() const noexcept {
        return skeletal ? skeletalMesh.asset : staticMesh.asset;
    }

    const ContentHash& Key() const noexcept {
        return skeletal ? skeletalMesh.key : staticMesh.key;
    }

    // 쿠킹하는 메시의 부품 번호다(경고에 쓴다). 편 부품이면 그것을 품은 부품의 것이다.
    uint32 part = 0;
    // 둘 가운데 skeletal이 고른 쪽만 채운다.
    bool skeletal = false;
    ReferencedMeshInput staticMesh;
    ReferencedSkeletalMeshInput skeletalMesh;
    // 부품 메시의 설정이다. 변위를 굽는 데만 쓴다(정적 메시만).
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
    // 스킨 메시면 붙임마다 영향이 있다: bones는 메시 본 번호, weights는 큰 것부터이고 합이
    // BoneWeightTotal이다.
    Array<PolyteAttachment> attachments;
    // 본을 PolyteMaxInfluences개보다 많이 따라가는 붙임이 있어 큰 것만 남겼다.
    bool trimmedInfluences = false;
};

// mesh의 assembly를 읽어 편다. 붙임이 없으면 out이 빈다. 의존 패키지를 열 수 있으므로 메시를 빌린
// 채 부르지 않는다.
//
// 오류(진단은 context.failure, 까닭은 로그, related는 값을 가진 메시나 부품의 패키지): 11.2절의
// 틀린 값은 InvalidSetting, 틀린 본 계층은 InvalidSkeletonData, 열 수 없는 부품은
// MissingDependency, 원본이 없는 부품은 InvalidSource, 부품의 변위는 CollectMeshDisplacement의
// 오류, 할당 실패.
ROCKS_MESHTOOLS_API Result<void> CollectMeshAssembly(CookContext& context, NamePool& names,
                                                     Name profileName, ObjectHandle mesh,
                                                     MeshAssemblyInput& out) noexcept;

// 결과를 바꾸는 값을 키에 적는다. 비었으면 아무것도 적지 않는다.
void WriteMeshAssemblyKey(NuggetKeyWriter& writer, const MeshAssemblyInput& assembly) noexcept;

// 부품마다의 빌드 결과다. shapes가 meshes의 원소를 가리킨다.
struct MeshAssemblyParts {
    explicit MeshAssemblyParts(Allocator& allocator) noexcept
        : meshes(allocator), shapes(allocator) {
    }

    Array<StaticMeshBuildResult> meshes;
    Array<MeshAssemblyPartShape> shapes;
};

// 부품을 모두 빌드한다. 변위를 굽는 부품이면 민다. out은 비어 있어야 하고 assembly는 out보다 오래
// 살아야 한다. 오류(진단은 context.failure): BuildReferencedLod와 BuildReferencedSkeletalMesh의
// 오류, 높이 그림의 오류, 할당 실패.
Result<void> BuildMeshAssemblyParts(CookContext& context, NamePool& names,
                                    const MeshAssemblyInput& assembly, WorkerScheduler* scheduler,
                                    Allocator& scratch, MeshAssemblyParts& out) noexcept;

// 편 부품의 번호를 쿠킹하는 메시의 것으로 바꾸고 같은 번호를 합친다.
void MergeUnmergedParts(const MeshAssemblyInput& assembly, Array<MeshUnmergedPart>& parts) noexcept;

} // namespace rocks::mesh_cook
