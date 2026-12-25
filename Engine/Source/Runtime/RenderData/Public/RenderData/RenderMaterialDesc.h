#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>
#include <RenderData/RenderIds.h>

// 렌더 머티리얼 기술이다(Docs/Design/Renderer 23.4절). 게임 lane이 머티리얼 에셋을 lease한 뒤
// 머티리얼 추가 명령으로 넘긴다. RenderData는 MaterialSchema에 의존할 수 없으므로(MaterialSchema가
// RenderData에 의존한다) 머티리얼 타입은 전방 선언으로만 받는다 — 정의는 렌더러가 include한다.
//
// 수명: parameters·artifacts·formatArtifacts는 쿠킹 Material 데이터를 빌린다. 게임 lane의 머티리얼
// lease가 그 머티리얼의 materialRemoves가 적용되고 그 프레임 GPU가 끝날 때까지 살린다(메시 bulk와
// 같은 규칙 — 22.2절). textures는 packet arena이고 렌더러가 복사한다.
// RenderMaterialUpdate::parameters도 같은 lease 규칙이다(다음 갱신이 적용되고 GPU가 끝날 때까지).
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

struct RenderMaterialDesc {
    // 파라미터 값 표다(Material::parameters 순 — RS0b는 머티리얼 기본값, 인스턴스 재정의는 MS6).
    Span<const material::MaterialParameterInfo> parameters;
    // 번역 결과 표다(Material::artifacts). 렌더러가 formatArtifacts에서 (장치 형식, 품질)로 고른다.
    Span<const material::MaterialArtifact> artifacts;
    Span<const material::MaterialFormatArtifact> formatArtifacts;
    // 쿠킹 데이터 검증의 표 크기다(Material::referencedTextures·parameterCollections 수).
    uint32 referencedTextureCount = 0;
    uint32 parameterCollectionCount = 0;
    // Material::referencedTextures 순 텍스처다(수가 referencedTextureCount와 같아야 한다 — 없는
    // 텍스처는 null로 둔다).
    Span<const RenderTextureRef> textures;
    // textures와 같은 순서의 크기다(수가 같아야 한다). packet arena이고 렌더러가 복사한다.
    Span<const RenderTextureExtent> textureExtents;
    // artifact 주인 번호 공간 순 subsurface profile이다(ResolveMaterialReferenceTables의
    // subsurfaceProfiles — 32.6.5절). 수가 subsurfaceProfileCount(쿠킹 데이터 검증의 profile 표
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
    // Material::referencedSparseVolumeTextures 순 SVT다(48.10절 3 — SparseVolumeTexture slot의
    // texture 번호 공간). 수가 referencedSparseVolumeTextureCount와 같아야 하고, null이 아닌 id는
    // 같은 packet까지 추가된 SVT여야 한다(아니면 그 머티리얼 추가 실패). null은 0 표본(없음
    // binding)이다. packet arena이고 렌더러가 복사한다.
    Span<const RenderSparseVolumeTextureId> sparseVolumeTextures;
    uint32 referencedSparseVolumeTextureCount = 0;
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
};

struct RenderMaterialAdd {
    RenderMaterialId id;
    RenderMaterialDesc desc;
};

// 파라미터·텍스처 교체다(artifact가 바뀌면 SceneChangeList::materialReplaces). 빈 span은 "바꾸지
// 않음"이 아니라 그대로 새 값이다(파라미터 표가 비어 있는 머티리얼). 수는 추가 때와 같아야 한다.
struct RenderMaterialUpdate {
    RenderMaterialId id;
    Span<const material::MaterialParameterInfo> parameters;
    Span<const RenderTextureRef> textures;
    // textures와 같은 순서·수의 크기다.
    Span<const RenderTextureExtent> textureExtents;
    // profile 표·override 교체다(RenderMaterialDesc와 같은 규칙 — 수는 추가 때의
    // subsurfaceProfileCount와 같아야 한다).
    Span<const RenderSubsurfaceProfileId> subsurfaceProfiles;
    RenderSubsurfaceProfileId subsurfaceProfileOverride;
    Span<const RenderToonProfileId> toonProfiles;
    RenderToonProfileId toonProfileOverride;
    // SVT 교체다(RenderMaterialDesc와 같은 규칙 — 수는 추가 때의
    // referencedSparseVolumeTextureCount와 같아야 한다).
    Span<const RenderSparseVolumeTextureId> sparseVolumeTextures;
    // 후처리 속성과 이름 바꾸기 교체다(RenderMaterialDesc와 같은 규칙 — 수는 달라도 된다).
    const material::MaterialPostProcessTraits* postProcess = nullptr;
    Span<const RenderUserSceneTextureOverride> userSceneTextureOverrides;
    Name sceneColorTextureName;
    // 최대 WPO 변위 교체다(RenderMaterialDesc와 같은 규칙).
    float maxWorldPositionOffset = 0.0f;
};

// id를 desc의 값으로 바꾸는 갱신이다. desc를 다시 채운 쪽은 필드를 손으로 옮기지 말고 이것을 쓴다.
// RenderMaterialUpdate에 필드를 더하면 여기에도 더한다(빠지면 렌더러가 갱신을 버리거나 값이
// 초기값으로 돌아간다). desc가 빌린 것은 그대로 빌린다.
inline RenderMaterialUpdate MakeRenderMaterialUpdate(RenderMaterialId id,
                                                     const RenderMaterialDesc& desc) noexcept {
    RenderMaterialUpdate update;
    update.id = id;
    update.parameters = desc.parameters;
    update.textures = desc.textures;
    update.textureExtents = desc.textureExtents;
    update.subsurfaceProfiles = desc.subsurfaceProfiles;
    update.subsurfaceProfileOverride = desc.subsurfaceProfileOverride;
    update.toonProfiles = desc.toonProfiles;
    update.toonProfileOverride = desc.toonProfileOverride;
    update.sparseVolumeTextures = desc.sparseVolumeTextures;
    update.postProcess = desc.postProcess;
    update.userSceneTextureOverrides = desc.userSceneTextureOverrides;
    update.sceneColorTextureName = desc.sceneColorTextureName;
    update.maxWorldPositionOffset = desc.maxWorldPositionOffset;
    return update;
}

// 인스턴스 section의 머티리얼 배정이다(null이면 머티리얼 없음 — section 판정 Skip).
struct RenderMaterialAssignment {
    RenderInstanceId instance;
    uint32 section = 0;
    RenderMaterialId material;
};

} // namespace rocks::render
