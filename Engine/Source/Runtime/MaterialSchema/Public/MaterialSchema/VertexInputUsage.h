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
// Polyte 정점 입력 타입 이름이다(UE bUsedWithNanite, Docs/Design/Polyte 6.2.3절). 사람이 고르지
// 않는다: 대상 profile이 Polyte를 켜면 쿠커가 StaticMesh를 쓰는 머티리얼에 더한다.
inline constexpr StringView PolyteVertexInputName = "Polyte";
// 지형 component가 쓰는 머티리얼마다 레벨 패키지가 내는 태그 키다(값 = 그 머티리얼·instance의
// AssetId 36자 소문자 텍스트 — 한 패키지에 여럿). VertexInputType과 달리 참조자 전체가 아니라 값이
// 가리키는 머티리얼 하나만 Terrain을 얻는다(12.8절 TNR4a — 레벨 패키지는 지형 밖 머티리얼도
// 참조한다).
inline constexpr StringView TerrainMaterialTagKey = "TerrainMaterial";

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
