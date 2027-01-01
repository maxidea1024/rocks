#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderMaterialCollection.h>

// 렌더 머티리얼 기술이다(Docs/Design/Renderer 23.4절). 게임 lane이 머티리얼 에셋을 lease한 뒤
// 머티리얼 추가 명령으로 넘긴다. RenderData는 MaterialSchema에 의존할 수 없으므로(MaterialSchema가
// RenderData에 의존한다) 머티리얼 타입은 전방 선언으로만 받는다 — 정의는 렌더러가 include한다.
//
// 수명: artifacts·formatArtifacts는 쿠킹 Material 데이터를 빌린다. 게임 lane의 머티리얼 lease가 그
// 머티리얼의 materialRemoves가 적용되고 그 프레임 GPU가 끝날 때까지 살린다(메시 bulk와 같은 규칙
// — 22.2절). textures는 packet arena이고 렌더러가 복사한다. parameters(RenderMaterialUpdate 것
// 포함)는 packet이 적용될 때까지만 살면 된다. 렌더러가 복사한다.
//
// 사용 예(게임 lane):
//   render::RenderMaterialDesc desc;
//   desc.parameters = material.parameters.View();
//   desc.artifacts = material.artifacts.View();
//   desc.formatArtifacts = material.formatArtifacts.View();
//   desc.referencedTextureCount = static_cast<uint32>(material.referencedTextures.Size());
//   desc.parameterCollectionCount = static_cast<uint32>(material.parameterCollections.Size());
//   desc.textures = textureRefs;   // referencedTextures 순
//   desc.textureExtents = textureExtents;   // textures와 같은 순서·수
//   desc.subsurfaceProfiles = profileIds;   // ResolveMaterialReferenceTables 순
//   desc.subsurfaceProfileCount = static_cast<uint32>(tables.subsurfaceProfiles.Size());
//   desc.sparseVolumeTextures = svtIds;   // referencedSparseVolumeTextures 순(없으면 null)
//   desc.referencedSparseVolumeTextureCount = static_cast<uint32>(svtIds.Size());
namespace rocks::material {

struct MaterialArtifact;
struct MaterialFormatArtifact;
struct MaterialParameterInfo;
struct MaterialPostProcessTraits;

} // namespace rocks::material

namespace rocks::render {

// 텍스처의 원래 크기다(쿠킹 mip 0 — 스트리밍으로 지금 올라온 mip과 상관없다, Docs/Design/Renderer
// 53.4절). 머티리얼의 텍스처 크기 노드가 읽는다. z는 배열이면 층 수, 볼륨이면 깊이, 나머지는
// 1이다. 텍스처가 없으면 (0, 0, 0)이다.
struct RenderTextureExtent {
    uint32 x = 0;
    uint32 y = 0;
    uint32 z = 0;

    bool operator==(const RenderTextureExtent&) const noexcept = default;
};

// 인스턴스가 바꾼 사용자 장면 텍스처 이름이다(UE FUserSceneTextureOverride): 머티리얼의 이름 key를
// value로 읽고 쓴다.
struct RenderUserSceneTextureOverride {
    Name key;
    Name value;

    bool operator==(const RenderUserSceneTextureOverride&) const noexcept = default;
};

// Polyte가 표면을 밀어내는 값이다(Docs/Design/Polyte 9.2절, UE FDisplacementScaling과
// FDisplacementFadeRange). 인스턴스가 바꾼 값은 이미 적용한 값이다(ResolveMaterialDisplacement).
// 변위를 쓰지 않는 머티리얼의 값은 읽지 않는다.
struct RenderMaterialDisplacement {
    // 높이 1과 0 사이의 길이(cm)와, 밀지 않는 높이다.
    float magnitude = 4.0f;
    float center = 0.5f;
    // 최대 변위가 화면에서 이 픽셀 수로 작아질 때 약해지기 시작하고, 0이 된다. 끝이 0이면 약해지지
    // 않는다.
    float fadeStartSizePixels = 0.0f;
    float fadeEndSizePixels = 0.0f;

    bool operator==(const RenderMaterialDisplacement&) const noexcept = default;
};

struct RenderMaterialDesc {
    // 파라미터 값 테이블이다(Material::parameters 순 — RS0b는 머티리얼 기본값, 인스턴스 재정의는
    // MS6).
    Span<const material::MaterialParameterInfo> parameters;
    // 번역 결과 테이블이다(Material::artifacts). 렌더러가 formatArtifacts에서 (장치 형식, 품질)로
    // 고른다.
    Span<const material::MaterialArtifact> artifacts;
    Span<const material::MaterialFormatArtifact> formatArtifacts;
    // 쿠킹 데이터 검증의 테이블 크기다(Material::referencedTextures·parameterCollections 수).
    uint32 referencedTextureCount = 0;
    uint32 parameterCollectionCount = 0;
    // Material::parameterCollections 순 기본값이다. 비우면 모든 컬렉션이 없는 것이고, 아니면 수가
    // parameterCollectionCount와 같아야 한다. 값이 바뀌면 materialReplaces로 다시 준다.
    Span<const RenderMaterialCollection> parameterCollections;
    // Material::referencedTextures 순 텍스처다(수가 referencedTextureCount와 같아야 한다 — 없는
    // 텍스처는 null로 둔다).
    Span<const RenderTextureRef> textures;
    // textures와 같은 순서의 크기다(수가 같아야 한다). packet arena이고 렌더러가 복사한다.
    Span<const RenderTextureExtent> textureExtents;
    // artifact 주인 번호 공간 순 subsurface profile이다(ResolveMaterialReferenceTables의
    // subsurfaceProfiles — 32.6.5절). 수가 subsurfaceProfileCount(쿠킹 데이터 검증의 profile 테이블
    // 크기)와 같아야 하고, 모두 같은 packet까지 추가된 profile이어야 한다(아니면 그 머티리얼 추가
    // 실패). packet arena이고 렌더러가 복사한다.
    Span<const RenderSubsurfaceProfileId> subsurfaceProfiles;
    uint32 subsurfaceProfileCount = 0;
    // 인스턴스 profile override다(ResolveMaterialSubsurfaceProfileOverride — null이면 없음). 있으면
    // 머티리얼의 모든 profile 칸과 기본 칸이 이 profile 행이다(UE MaterialInstance.cpp:301–337).
    RenderSubsurfaceProfileId subsurfaceProfileOverride;
    // artifact 주인 번호 공간 순 toon profile이다(ResolveMaterialReferenceTables의 toonProfiles —
    // ToonShading 5절). 수·수명·같은 packet 규칙은 subsurfaceProfiles와 같다. override가 있으면
    // 모든 toon profile 칸이 그 행이고, profile이 없는 노드는 그대로 기본 행이다.
    Span<const RenderToonProfileId> toonProfiles;
    uint32 toonProfileCount = 0;
    RenderToonProfileId toonProfileOverride;
    // 같은 규칙의 specular profile이다(ResolveMaterialReferenceTables의 specularProfiles —
    // LayeredSurface 12.3절).
    Span<const RenderSpecularProfileId> specularProfiles;
    uint32 specularProfileCount = 0;
    RenderSpecularProfileId specularProfileOverride;
    // Material::referencedSparseVolumeTextures 순 SVT다(48.10절 3 — SparseVolumeTexture slot의
    // texture 번호 공간). 수가 referencedSparseVolumeTextureCount와 같아야 하고, null이 아닌 id는
    // 같은 packet까지 추가된 SVT여야 한다(아니면 그 머티리얼 추가 실패). null은 0 샘플(없음
    // binding)이다. packet arena이고 렌더러가 복사한다.
    Span<const RenderSparseVolumeTextureId> sparseVolumeTextures;
    uint32 referencedSparseVolumeTextureCount = 0;
    // artifact 주인 번호 공간 순 런타임 가상 텍스처다(ResolveMaterialReferenceTables의
    // virtualTextures와 그 뒤의 override — VirtualTexture 7.7절). 쿠킹 데이터 검증의 테이블 크기는
    // 이 수다. 에셋의 id라 장면에 그 가상 텍스처가 없어도 되고(비어 있는 것으로 읽는다), null도
    // 비어 있는 것이다. packet이 적용될 때까지만 살면 되고 렌더러가 복사한다.
    Span<const RenderVirtualTextureId> virtualTextures;
    // textures가 가리키는 삽입 텍스처의 내용이 바뀐 번호다(45.2.12절 개정 650). 텍스처 id는
    // 그대로인데 그림이 달라졌음을 알린다. 추가 뒤의 갱신에서 값이 다르면 텍스처를 바꾼 것과 같다.
    // 모양이 텍스처에 달린 머티리얼은 스트리밍하는 텍스처의 큰 mip이 처음 다 올라왔을 때도 오른다
    // (Docs/Design/TextureStreaming 5.7.7절).
    uint64 textureContentRevision = 0;
    // 값을 바꾼 때가 아니라 나중에 텍스처의 그림이 바뀐 번호다: 바꾼 텍스처가 늦게 올라왔거나,
    // 그리던 텍스처를 다시 저장했거나, 읽지 못한 mip을 뒤에 읽었다. 다르면 이 머티리얼로 그려 둔
    // 런타임 가상 텍스처의 페이지를 다시 그린다. 렌더러는 파라미터 값이 바뀐 것만으로는 다시 그리지
    // 않으므로 (Docs/Design/VirtualTexture 8.3절) 따로 알린다.
    uint64 lateTextureRevision = 0;
    // 후처리 머티리얼 속성이다(51.9.6절 PP6c). 인스턴스가 바꾼 자리와 priority는 이미 적용한
    // 값이다. null이면 후처리로 그릴 수 없다. 렌더러가 복사한다.
    const material::MaterialPostProcessTraits* postProcess = nullptr;
    // 인스턴스의 사용자 장면 텍스처 이름 바꾸기다(없으면 빔). packet arena이고 렌더러가 복사한다.
    Span<const RenderUserSceneTextureOverride> userSceneTextureOverrides;
    // 사용자 장면 텍스처 이름 가운데 보통 장면 색을 뜻하는 것이다(UE NAME_SceneColor — 호스트가 그
    // 이름 pool의 "SceneColor"를 준다). None이면 그런 이름이 없다.
    Name sceneColorTextureName;
    // 최대 WPO 변위(cm)다(Docs/Design/Renderer 53.5절 FU5). 0이면 제한이 없다. 인스턴스가 바꾼 값은
    // 이미 적용한 값이다(ResolveMaterialMaxWorldPositionOffset). 유한한 0 이상이어야 한다.
    float maxWorldPositionOffset = 0.0f;
    // 모두 유한해야 하고, 픽셀 수는 0 이상이어야 한다.
    RenderMaterialDisplacement displacement;
};

struct RenderMaterialAdd {
    RenderMaterialId id;
    RenderMaterialDesc desc;
};

// 파라미터·텍스처 교체다(artifact가 바뀌면 SceneChangeList::materialReplaces). 빈 span은 "바꾸지
// 않음"이 아니라 그대로 새 값이다(파라미터 테이블이 비어 있는 머티리얼). 수는 추가 때와 같아야
// 한다.
struct RenderMaterialUpdate {
    RenderMaterialId id;
    Span<const material::MaterialParameterInfo> parameters;
    Span<const RenderTextureRef> textures;
    // textures와 같은 순서·수의 크기다.
    Span<const RenderTextureExtent> textureExtents;
    // profile 테이블·override 교체다(RenderMaterialDesc와 같은 규칙 — 수는 추가 때의
    // subsurfaceProfileCount와 같아야 한다).
    Span<const RenderSubsurfaceProfileId> subsurfaceProfiles;
    RenderSubsurfaceProfileId subsurfaceProfileOverride;
    Span<const RenderToonProfileId> toonProfiles;
    RenderToonProfileId toonProfileOverride;
    Span<const RenderSpecularProfileId> specularProfiles;
    RenderSpecularProfileId specularProfileOverride;
    // SVT 교체다(RenderMaterialDesc와 같은 규칙 — 수는 추가 때의
    // referencedSparseVolumeTextureCount와 같아야 한다).
    Span<const RenderSparseVolumeTextureId> sparseVolumeTextures;
    // 런타임 가상 텍스처 교체다(RenderMaterialDesc와 같은 규칙 — 수는 추가 때와 같아야 한다).
    Span<const RenderVirtualTextureId> virtualTextures;
    // 텍스처 내용의 번호다(RenderMaterialDesc와 같다).
    uint64 textureContentRevision = 0;
    // 텍스처의 그림이 늦게 바뀐 번호다(RenderMaterialDesc와 같다).
    uint64 lateTextureRevision = 0;
    // 후처리 속성과 이름 바꾸기 교체다(RenderMaterialDesc와 같은 규칙 — 수는 달라도 된다).
    const material::MaterialPostProcessTraits* postProcess = nullptr;
    Span<const RenderUserSceneTextureOverride> userSceneTextureOverrides;
    Name sceneColorTextureName;
    // 최대 WPO 변위 교체다(RenderMaterialDesc와 같은 규칙).
    float maxWorldPositionOffset = 0.0f;
    // 변위 값 교체다(RenderMaterialDesc와 같은 규칙).
    RenderMaterialDisplacement displacement;
};

// 인스턴스 section의 머티리얼 배정이다(null이면 머티리얼 없음 — section 판정 Skip). section의
// Polyte 대체 머티리얼도 함께 바꾼다. polyteMaterial이 null이면 그 section에는 대체가 없다
// (RenderInstanceDesc::polyteSectionMaterials).
struct RenderMaterialAssignment {
    RenderInstanceId instance;
    uint32 section = 0;
    RenderMaterialId material;
    RenderMaterialId polyteMaterial = {};
};

} // namespace rocks::render
