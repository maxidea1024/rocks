#pragma once

#include <Base/Types.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Containers/Span.h>
#include <UiCore/Rendering/UiTexture.h>

// UI 머티리얼 id·기술이다(Docs/Design/UiToolkit 41.4절 b2, UE FSlateBrush resource object가
// 머티리얼일 때). UiCore는 머티리얼 모듈에 의존하지 않으므로 머티리얼 타입은 전방 선언으로만
// 받는다(RenderData RenderMaterialDesc와 같은 방식) — 정의는 렌더러 구현(UiRender)이 include한다.
//
// 수명: 모든 칸은 부르는 동안만 빌린다. 렌더러가 필요한 것(파라미터 값 표·artifact 표·텍스처 id)을
// 돌아오기 전에 복사한다(텍스처 픽셀과 같은 규칙 — UiRenderer에는 GPU 완료를 알릴 길이 없다).
// 그래서 동적 인스턴스는 갱신 뒤 자기 표를 바로 고쳐 써도 되고, 에셋 lease는 ReleaseMaterial 뒤
// 바로 놓아도 된다.
//
// 사용 예(머티리얼 에셋을 lease한 쪽):
//   ui::UiMaterialDesc desc;
//   desc.parameters = material.parameters.View();
//   desc.artifacts = material.artifacts.View();
//   desc.formatArtifacts = material.formatArtifacts.View();
//   desc.referencedTextureCount = static_cast<uint32>(material.referencedTextures.Size());
//   desc.parameterCollectionCount = static_cast<uint32>(material.parameterCollections.Size());
//   desc.textures = textureIds;   // referencedTextures 순 + 런타임 칸(b4)
//   auto id = renderer.CreateMaterial(desc);
//   brush.material = id.Value();
namespace rocks::material {

struct MaterialArtifact;
struct MaterialFormatArtifact;
struct MaterialParameterInfo;

} // namespace rocks::material

namespace rocks::render {

struct RenderMaterialCollection;

} // namespace rocks::render

namespace rocks::ui {

// 렌더러가 발급하는 머티리얼 id다(slot과 세대를 담은 불투명 값). 그리기 명령의 material이 이것이다.
using UiMaterialId = SlotHandle;

// 머티리얼이 없다는 표지다(brush는 resource 이미지·단색으로 그린다).
inline constexpr UiMaterialId NoUiMaterial{};

struct UiMaterialDesc {
    // 파라미터 값 표다(Material::parameters 순, 동적 인스턴스면 그 값 표). 텍스처 값은 렌더 표
    // 공간 번호다(41.12절 3항): 머티리얼이면 referencedTextures 번호, 머티리얼 인스턴스면
    // BuildMaterialTextureTable이 override 텍스처를 덧붙이고 고친 번호.
    Span<const material::MaterialParameterInfo> parameters;
    // 번역 결과 표다. 렌더러가 formatArtifacts에서 (장치 형식, 품질)로 고른다.
    Span<const material::MaterialArtifact> artifacts;
    Span<const material::MaterialFormatArtifact> formatArtifacts;
    // 렌더 표 공간의 텍스처 수다(머티리얼이면 referencedTextures 수, 인스턴스면 override를 덧붙인
    // 표 크기 — 쿠킹 데이터 검증의 표 크기 이상이다)와 parameterCollections 수다.
    uint32 referencedTextureCount = 0;
    uint32 parameterCollectionCount = 0;
    // parameterCollections 순 기본값이다(Docs/Design/MaterialSystem 9.10절). 비우면 모든 컬렉션이
    // 없는 것이고, 아니면 수가 parameterCollectionCount와 같아야 한다. 없는 컬렉션을 읽는
    // 머티리얼은 그리지 않는다(대체 머티리얼).
    Span<const render::RenderMaterialCollection> parameterCollections;
    // sparse volume texture 표 크기다(머티리얼이면 referencedSparseVolumeTextures 수, 인스턴스면
    // override를 덧붙인 표 크기 — 쿠킹 데이터 검증에 쓴다). UI는 SVT를 그리지 않는다: 고른
    // artifact가 SVT를 표본하면 그 머티리얼은 Failed다(MaterialSystem 6.14절 8항).
    uint32 referencedSparseVolumeTextureCount = 0;
    // 런타임 가상 텍스처 표 크기다(규칙은 같다). UI 영역의 셰이더는 가상 텍스처를 읽지 않지만
    // (VirtualTexture 7.6절) 파라미터 표에는 그 번호가 남는다.
    uint32 virtualTextureCount = 0;
    // 텍스처다. 앞 referencedTextureCount 칸은 렌더 표 순(없는 텍스처는 NoUiTexture)이고, 그 뒤는
    // 소유자가 붙인 런타임 칸이다(참조 번호 referencedTextureCount + k — MaterialSystem 9.6절).
    // 수가 referencedTextureCount보다 작으면 InvalidArgument다.
    Span<const UiTextureId> textures;
    // 시간을 멈춘 채 그린다. 켜면 이 머티리얼이 읽는 시간 셋이 0이다(에디터의 노드 미리보기 —
    // Docs/Design/MaterialEditor 12.5b절, UE FPreviewElement의 bIsRealtime).
    bool freezeTime = false;
};

// 머티리얼 시간 값이다(초 — 머티리얼 Time·RealTime·DeltaTime 식, UE Slate의 FApp 시간). 호스트가
// 프레임마다 UiDrawBuffer::SetMaterialTime으로 넣는다(Docs/Design/UiToolkit 41.11절 b3b 10항).
struct UiMaterialTime {
    // 멈춤·시간 배율을 따르는 시간이다.
    float time = 0.0f;
    // 실제 경과 시간이다.
    float realTime = 0.0f;
    // 앞 프레임부터의 시간이다.
    float deltaTime = 0.0f;
};

} // namespace rocks::ui
