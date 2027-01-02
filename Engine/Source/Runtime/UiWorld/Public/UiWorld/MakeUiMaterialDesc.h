#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <RenderData/RenderMaterialDesc.h>
#include <UiCore/Rendering/UiMaterial.h>
#include <UiCore/Rendering/UiTexture.h>

namespace rocks {
class Material;
} // namespace rocks

namespace rocks::ui {

// 머티리얼 에셋을 UI 머티리얼 기술로 옮긴다(Docs/Design/UiToolkit 41.16절 6항 — 세계 렌더
// RenderMaterialDesc와 같은 필드 규칙, 41.15절 2항). 입구가 둘이다.
//
// - Material 객체(이미 읽은 머티리얼 — 갤러리 LoadBlocking)에서: textures는 referencedTextures 순
//   UI 텍스처 id이고 수가 같아야 한다(없는 텍스처는 NoUiTexture). out은 Material 배열과 textures를
//   빌리므로 Material lease와 textures보다 오래 쓰지 않는다. 파라미터 컬렉션의 값은 채우지 않으므로
//   컬렉션을 읽는 머티리얼은 대체 머티리얼로 그려진다(아래 입구를 쓴다).
// - MaterialRenderCache 기술(Material·MaterialInstance)에서: textures는 desc.textures 칸 순 UI
//   텍스처 id이고 수가 desc.referencedTextureCount와 같아야 한다. out은 캐시 항목과 textures를
//   빌린다.
//
// 오류: textures 수가 다르면 InvalidArgument(out은 그대로).
//
// 사용 예:
//   Array<UiTextureId> slots(allocator);
//   (void)slots.TryResize(material.referencedTextures.Size());   // 모두 NoUiTexture
//   UiMaterialDesc desc;
//   if (MakeUiMaterialDesc(material, slots.View(), desc)) { renderer.CreateMaterial(desc); }
ROCKS_UIWORLD_API Result<void> MakeUiMaterialDesc(const Material& material,
                                                  Span<const UiTextureId> textures,
                                                  UiMaterialDesc& out) noexcept;
ROCKS_UIWORLD_API Result<void> MakeUiMaterialDesc(const render::RenderMaterialDesc& material,
                                                  Span<const UiTextureId> textures,
                                                  UiMaterialDesc& out) noexcept;

} // namespace rocks::ui
