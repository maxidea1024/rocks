#pragma once

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <Terrain/Patches/TerrainPatchAlphaSettings.h>
#include <Terrain/Patches/TerrainPatchBlendMode.h>
#include <Terrain/Patches/TerrainPatchSourceKind.h>
#include <Terrain/Patches/TerrainPatchTextureChannel.h>
#include <Terrain/Patches/TerrainPatchTextureTransform.h>
#include <Texture/Texture.h>

namespace rocks {

// 텍스처 패치가 칠 layer 하나에 칠하는 방법이다(Docs/Design/Terrain 15.5절 — UE
// ULandscapeWeightPatchTextureInfo). TerrainTexturePatch의 weightPatches 원소다. 같은 칠 layer가
// 둘이면 앞의 것만 쓴다.
//
// 사용 예:
//   TerrainWeightPatch gravel(allocator);
//   gravel.layerName = names.TryIntern("Gravel").Value();
//   gravel.source = TerrainPatchSourceKind::TextureAsset;
//   (void)gravel.texture.TryAssign(gravelMaskId, StringView());
ROCKS_STRUCT()
struct TerrainWeightPatch {
    ROCKS_GENERATED_BODY()

    explicit TerrainWeightPatch(Allocator& allocator) noexcept
        : texture(allocator), alpha(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Weight Patch", DisplayName = "Target Layer Name",
                   Help = "Name of the target layer to paint.")
    Name layerName;

    ROCKS_PROPERTY(Edit, Category = "Weight Patch", DisplayName = "Affects Visibility Layer",
                   Help = "If true, the patch makes holes in the terrain instead of painting the "
                          "target layer.")
    bool editVisibility = false;

    ROCKS_PROPERTY(Edit, Category = "Weight Patch", DisplayName = "Source Mode",
                   Help = "Where the weights come from.")
    TerrainPatchSourceKind source = TerrainPatchSourceKind::None;

    ROCKS_PROPERTY(Edit, Category = "Weight Patch", DisplayName = "Texture Asset",
                   ShowIf = "source == TerrainPatchSourceKind::TextureAsset",
                   AllowedTypes = "rocks::Texture2D,rocks::RenderTargetTexture2D",
                   Help = "Texture or render target to use when the source mode is Texture Asset. "
                          "A render target is read again whenever something draws to it.")
    SoftObjectRef<Texture> texture;

    ROCKS_PROPERTY(Edit, Category = "Weight Patch", DisplayName = "Texture Transform",
                   ShowIf = "source != TerrainPatchSourceKind::None",
                   Help = "How the texture is placed on the patch.")
    TerrainPatchTextureTransform transform;

    ROCKS_PROPERTY(Edit, Category = "Weight Patch", DisplayName = "Texture Channel",
                   ShowIf = "source == TerrainPatchSourceKind::TextureAsset",
                   Help = "Channel of the texture used as weight.")
    TerrainPatchTextureChannel channel = TerrainPatchTextureChannel::Red;

    ROCKS_PROPERTY(Edit, InlineToggle, Category = "Weight Patch",
                   Help = "If true, the weight patch uses its own alpha settings instead of the "
                          "ones of the terrain patch.")
    bool overrideAlpha = false;

    ROCKS_PROPERTY(Edit, Category = "Weight Patch", DisplayName = "Override Alpha Settings",
                   EnableIf = "overrideAlpha", Help = "Alpha settings of this weight patch.")
    TerrainPatchAlphaSettings alpha;

    ROCKS_PROPERTY(Edit, InlineToggle, Category = "Weight Patch",
                   Help = "If true, the weight patch uses its own blend mode instead of the one "
                          "of the terrain patch.")
    bool overrideBlendMode = false;

    ROCKS_PROPERTY(Edit, Category = "Weight Patch", DisplayName = "Override Blend Mode",
                   EnableIf = "overrideBlendMode", Help = "Blend mode of this weight patch.")
    TerrainPatchBlendMode blendMode = TerrainPatchBlendMode::AlphaBlend;

    // source가 Internal일 때 쓰는 데이터의 id다(TerrainTexturePatch::FindData).
    ROCKS_PROPERTY()
    Guid data;
};

} // namespace rocks
