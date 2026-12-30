// 라이트맵 atlas 텍스처 설정 규칙(Docs/Design/Ignis 14.6.4절).
#include <Base/Compiler.h>
#include <StaticLighting/Lightmap/LightmapTextureSettings.h>

namespace rocks {

StringView LightmapTextureKindName(LightmapTextureKind kind) noexcept {
    switch (kind) {
    case LightmapTextureKind::HqCoefficients:
        return "HqCoefficients";
    case LightmapTextureKind::LqCoefficients:
        return "LqCoefficients";
    case LightmapTextureKind::SkyOcclusion:
        return "SkyOcclusion";
    case LightmapTextureKind::StaticShadow:
        return "StaticShadow";
    }

    return StringView();
}

#if ROCKS_WITH_EDITOR_DATA
void ConfigureLightmapTexture(Texture2D& texture, LightmapTextureKind kind,
                              bool compress) noexcept {
    const bool shadow = kind == LightmapTextureKind::StaticShadow;
    texture.srgb = 0;
    texture.mipGenSettings = TextureMipGenSettings::LeaveExistingMips;
    texture.compressionSettings = TextureCompressionSettings::Default;
    texture.lodGroup = shadow ? TextureGroup::Shadowmap : TextureGroup::Lightmap;
    texture.compressionNoAlpha = kind == LightmapTextureKind::LqCoefficients ? 1u : 0u;
    texture.compressionNone = shadow || !compress ? 1u : 0u;
}
#endif

} // namespace rocks
