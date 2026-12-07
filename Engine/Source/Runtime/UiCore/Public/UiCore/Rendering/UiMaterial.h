#pragma once

#include <Base/Types.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Containers/Span.h>
#include <UiCore/Rendering/UiTexture.h>

// UI 머티리얼 id·기술이다(Docs/Design/UiToolkit 41.4절 b2, UE FSlateBrush resource object가
// 머티리얼일 때). UiCore는 머티리얼 모듈에 의존하지 않으므로 머티리얼 타입은 전방 선언으로만
// 받는다(RenderData RenderMaterialDesc와 같은 방식) — 정의는 렌더러 구현(UiRender)이 include한다.
//
// 수명: parameters·artifacts·formatArtifacts는 쿠킹 Material 데이터(또는 동적 인스턴스의 파라미터
// 표)를 빌린다. 부르는 쪽 lease가 ReleaseMaterial(또는 다음 UpdateMaterial) 뒤 그 프레임 GPU
// 완료까지 살린다(텍스처 해제와 같은 규칙 — 렌더러가 그 뒤 놓는다). textures는 렌더러가 복사한다.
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

namespace rocks::ui {

// 렌더러가 발급하는 머티리얼 id다(slot과 세대를 담은 불투명 값). 그리기 명령의 material이 이것이다.
using UiMaterialId = SlotHandle;

// 머티리얼이 없다는 표지다(brush는 resource 이미지·단색으로 그린다).
inline constexpr UiMaterialId NoUiMaterial{};

struct UiMaterialDesc {
    // 파라미터 값 표다(Material::parameters 순, 동적 인스턴스면 그 값 표).
    Span<const material::MaterialParameterInfo> parameters;
    // 번역 결과 표다. 렌더러가 formatArtifacts에서 (장치 형식, 품질)로 고른다.
    Span<const material::MaterialArtifact> artifacts;
    Span<const material::MaterialFormatArtifact> formatArtifacts;
    // 쿠킹 데이터 검증의 표 크기다(Material::referencedTextures·parameterCollections 수).
    uint32 referencedTextureCount = 0;
    uint32 parameterCollectionCount = 0;
    // 텍스처다. 앞 referencedTextureCount 칸은 Material::referencedTextures 순(없는 텍스처는
    // NoUiTexture)이고, 그 뒤는 소유자가 붙인 런타임 칸이다(참조 번호 referencedTextureCount + k —
    // MaterialSystem 9.6절). 수가 referencedTextureCount보다 작으면 InvalidArgument다.
    Span<const UiTextureId> textures;
};

} // namespace rocks::ui
