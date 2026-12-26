#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

// 머티리얼 사용 대상이다(Docs/Design/MaterialSystem 8.4·19.10절, 결정 MD6). 정점 입력 타입 이름의
// 집합이다(UE bUsedWith* 플래그 대응). 선언 값이고, 쿠커가 참조로 유도한 대상을 더한다(8.4절). 아직
// 없는 정점 입력 타입 이름도 담을 수 있다: 그 타입이 등록되기 전에는 쿠킹 진단(정보)이다.
namespace rocks::material {

// 메시 에셋이 쓰는 정점 입력 타입마다 내는 패키지 태그 키다(값 = 정점 입력 타입 이름 — 쿠커가 색인
// 역방향 Hard 참조로 머티리얼 사용 대상을 유도한다, Docs/Design/MaterialSystem 8.4절·12.8절 MS3g).
inline constexpr StringView VertexInputTypeTagKey = "VertexInputType";

// UE bUsedWithStaticMesh 기본값(true)에 대응하는 기본 정점 입력 타입 이름이다(MeshAnimationAssets
// MR4).
inline constexpr StringView StaticMeshVertexInputName = "StaticMesh";
// skinned 메시 정점 입력 타입 이름이다(UE GPU skin vertex factory — 8.4절 개정 60). morph target이
// 있는 skinned 메시는 morph 혼합 정점 입력(UE morph 쪽 GPU skin factory)도 함께 쓴다 — 메시는 두
// 이름 모두 VertexInputType 태그로 낸다. 렌더러(RenderBase)가 같은 이름으로 정점 입력 타입을
// 등록한다.
inline constexpr StringView SkinnedMeshVertexInputName = "SkinnedMesh";
inline constexpr StringView SkinnedMeshMorphVertexInputName = "SkinnedMeshMorph";
// 천 섹션이 있는 skinned 메시의 천 정점 입력 타입 이름이다(UE bUsedWithClothing — 천 정점 팩토리,
// Docs/Design/Renderer 38.5e절 RS12e). 천 섹션이 있는 메시는 이 이름도 VertexInputType 태그로 낸다.
inline constexpr StringView SkinnedMeshClothVertexInputName = "SkinnedMeshCloth";
// 스플라인 메시 정점 입력 타입 이름이다(UE bUsedWithSplineMeshes, Docs/Design/Renderer 56.8절).
// 메시 에셋은 자기가 휘어 그려질지 모르므로, 메시를 놓은 레벨과 prefab이 아래 두 태그로 알린다.
inline constexpr StringView SplineMeshVertexInputName = "SplineMesh";
// 레벨이 스플라인 메시로 놓은 에셋마다 내는 패키지 태그 키다(값 = 메시나 바꾼 머티리얼의 에셋 id).
// 그 머티리얼, 또는 그 메시가 쓰는 머티리얼이 SplineMeshVertexInputName의 사용 대상이 된다.
inline constexpr StringView SplineMeshAssetTagKey = "VertexInputAsset.SplineMesh";
// 메시를 다른 정점 입력으로 그리는 컴포넌트를 가진 prefab이 내는 패키지 태그 키다(값 = 정점 입력
// 타입 이름). 그 prefab이 참조하는 메시와 머티리얼 모두가 사용 대상이 된다.
inline constexpr StringView MeshVertexInputTypeTagKey = "MeshVertexInputType";
// 메시가 쓰는 정점 입력 타입 이름 전부다. 메시에 쓰지 않는 머티리얼 변형(지형 조합)이 사용 대상에서
// 뺄 때 쓴다. 메시 정점 입력을 더하면 여기에도 더한다.
inline constexpr StringView MeshVertexInputNames[] = {
    StaticMeshVertexInputName, SkinnedMeshVertexInputName, SkinnedMeshMorphVertexInputName,
    SkinnedMeshClothVertexInputName, SplineMeshVertexInputName};
// 지형 정점 입력 타입 이름이다(UE bIsUsedWithLandscape — 지형 정점 팩토리,
// Docs/Design/MaterialSystem 8.4절 개정 143·Renderer 45장). 렌더러가 같은 이름으로 정점 입력 타입을
// 등록한다(TNR1b).
inline constexpr StringView TerrainVertexInputName = "Terrain";
// 입자 sprite 정점 입력 타입 이름이다(UE bUsedWithNiagaraSprites·bUsedWithParticleSprites — sprite
// 정점 팩토리, Docs/Design/Renderer 53.13절 FU13). 렌더러가 같은 이름으로 정점 입력 타입을
// 등록한다.
inline constexpr StringView PlumeSpriteVertexInputName = "PlumeSprite";
// 입자 ribbon 정점 입력 타입 이름이다(UE bUsedWithNiagaraRibbons·bUsedWithBeamTrails — ribbon 정점
// 팩토리, Docs/Design/Renderer 53.13b절 FU13b).
inline constexpr StringView PlumeRibbonVertexInputName = "PlumeRibbon";
// 입자 mesh 정점 입력 타입 이름이다(UE bUsedWithNiagaraMeshParticles·bUsedWithMeshParticles — mesh
// 입자 정점 팩토리, Docs/Design/Renderer 53.13c절 FU13c).
inline constexpr StringView PlumeMeshVertexInputName = "PlumeMesh";
// 입자가 쓰는 정점 입력 타입 이름 전부다. 쓰임은 MeshVertexInputNames와 같다.
inline constexpr StringView PlumeVertexInputNames[] = {
    PlumeSpriteVertexInputName, PlumeRibbonVertexInputName, PlumeMeshVertexInputName};
// Polyte 정점 입력 타입 이름이다(UE bUsedWithNanite, Docs/Design/Polyte 6.2.3절). 사람이 고르지
// 않는다: 대상 profile이 Polyte를 켜면 쿠커가 StaticMesh를 쓰는 머티리얼에 더하고, 끄면 지형의
// Polyte 조합(Docs/Design/Terrain 16.5절)처럼 이름을 직접 담은 머티리얼에서도 뺀다.
inline constexpr StringView PolyteVertexInputName = "Polyte";
// 머티리얼을 render target에 그리는 사각형의 정점 입력 타입
// 이름이다(Docs/Design/RenderTargetTexture 7.3절). 그리는 코드만 아는 용도라 쿠커가 유도하지
// 못한다. RenderTargetScene::DrawMaterial에 쓸 Surface 머티리얼에 직접 넣는다. UserInterface
// 머티리얼은 넣지 않아도 된다.
inline constexpr StringView RenderTargetQuadVertexInputName = "RenderTargetQuad";

ROCKS_STRUCT()
struct VertexInputUsage {
    ROCKS_GENERATED_BODY()

    explicit VertexInputUsage(Allocator& allocator) noexcept : vertexInputs(allocator) {
    }

    // 선언 순서이고 중복이 없다(AddVertexInput으로만 넣는다).
    ROCKS_PROPERTY(Edit, Category = "Usage",
                   Help =
                       "Vertex input types this material is compiled for. The cooker also adds the "
                       "types of the meshes that use it.")
    Array<Name> vertexInputs;
};

// name이 있는가(Name 비교 규칙).
ROCKS_MATERIALSCHEMA_API bool ContainsVertexInput(const VertexInputUsage& usage,
                                                  Name name) noexcept;

// name이 없으면 끝에 더한다(있으면 아무것도 하지 않고 성공). 오류: None 이름 InvalidArgument, 할당
// 실패.
ROCKS_MATERIALSCHEMA_API Result<void> AddVertexInput(VertexInputUsage& usage, Name name) noexcept;

} // namespace rocks::material
