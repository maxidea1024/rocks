#pragma once

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <Terrain/Patches/TerrainPatchAlphaSourceKind.h>
#include <Terrain/Patches/TerrainPatchTextureChannel.h>
#include <Terrain/Patches/TerrainPatchTextureTransform.h>
#include <Texture/Texture.h>

namespace rocks {

// 텍스처 패치의 alpha 설정이다(Docs/Design/Terrain 15.5절 — UE
// FLandscapeTexturePatchAlphaSettings). 읽은 값을 가장자리 감쇠에 곱한다.
//
// 사용 예(높이 텍스처의 alpha channel로 가리기):
//   TerrainPatchAlphaSettings alpha(allocator);
//   alpha.source = TerrainPatchAlphaSourceKind::SourceTextureChannel;
ROCKS_STRUCT()
struct TerrainPatchAlphaSettings {
    ROCKS_GENERATED_BODY()

    explicit TerrainPatchAlphaSettings(Allocator& allocator) noexcept : texture(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Texture Alpha Settings", DisplayName = "Source Mode",
                   Help = "Where the alpha comes from.")
    TerrainPatchAlphaSourceKind source = TerrainPatchAlphaSourceKind::None;

    ROCKS_PROPERTY(Edit, Category = "Texture Alpha Settings", DisplayName = "Alpha Texture",
                   ShowIf = "source == TerrainPatchAlphaSourceKind::TextureAsset",
                   AllowedTypes = "rocks::Texture2D,rocks::RenderTargetTexture2D",
                   Help = "Alpha texture or render target to use when the source mode is Texture "
                          "Asset.")
    SoftObjectRef<Texture> texture;

    ROCKS_PROPERTY(Edit, Category = "Texture Alpha Settings", DisplayName = "Alpha Channel",
                   ShowIf = "source == TerrainPatchAlphaSourceKind::TextureAsset || "
                            "source == TerrainPatchAlphaSourceKind::SourceTextureChannel",
                   Help = "Channel of the texture used as alpha.")
    TerrainPatchTextureChannel channel = TerrainPatchTextureChannel::Alpha;

    ROCKS_PROPERTY(Edit, Category = "Texture Alpha Settings",
                   DisplayName = "Alpha Texture Transform",
                   ShowIf = "source == TerrainPatchAlphaSourceKind::TextureAsset || "
                            "source == TerrainPatchAlphaSourceKind::Internal",
                   Help = "How the alpha texture is placed on the patch.")
    TerrainPatchTextureTransform transform;

    // source가 Internal일 때 쓰는 데이터의 id다(TerrainTexturePatch::FindData).
    ROCKS_PROPERTY()
    Guid data;
};

} // namespace rocks
