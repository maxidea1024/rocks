#include "AtlasUpload.h"

#include <Core/ScopeExit.h>
#include <TraceCapture/TraceCounter.h>
#include <UiRender/GlyphCacheTextures.h>

// 글리프 cache 텍스처의 렌더러 쪽이다(Docs/Design/UiToolkit 9.1절 UW2·18.4절).
namespace rocks::ui {

namespace {

// 살아 있는 모든 글리프 cache의 합이다(Docs/Design/UiToolkit 53.10.4절 4항).
TraceCounter GlyphPages{"ui.atlas.glyph_pages", TraceCounterKind::Integer};
TraceCounter GlyphBytes{"ui.atlas.glyph_bytes", TraceCounterKind::Integer, TraceCounterUnit::Bytes};

UiTextureDesc DescOf(const text::FontTextureInfo& texture) noexcept {
    UiTextureDesc desc;
    desc.width = texture.width;
    desc.height = texture.height;
    desc.usage = UiTextureUsage::Dynamic;
    switch (texture.content) {
    case text::FontAtlasContent::Color:
        desc.format = UiTextureFormat::Bgra8Srgb;
        desc.sampling = UiTextureSampling::Image;
        break;
    case text::FontAtlasContent::DistanceField:
        desc.format = UiTextureFormat::Rgba8;
        desc.sampling = UiTextureSampling::Image;
        break;
    case text::FontAtlasContent::Alpha:
    default:
        desc.format = UiTextureFormat::R8;
        desc.sampling = UiTextureSampling::Mask;
        break;
    }

    return desc;
}

} // namespace

GlyphCacheTextures::GlyphCacheTextures(Allocator& allocator, UiRenderer& renderer) noexcept
    : renderer_(renderer), textures_(allocator) {
}

GlyphCacheTextures::~GlyphCacheTextures() noexcept {
    Reset();
}

Result<void> GlyphCacheTextures::Upload(text::GlyphCache& cache) noexcept {
    const uint32 count = cache.TextureCount();
    uint64 bytes = 0;
    // 중간에 실패해도 그때까지 맞춘 텍스처를 센다.
    ROCKS_ON_SCOPE_EXIT {
        PublishCounters(bytes);
    };
    for (uint32 index = 0; index < count; ++index) {
        auto info = cache.Texture(index);
        if (!info) {
            return Result<void>::Failure(info.Error());
        }

        const text::FontTextureInfo& texture = info.Value();
        text::AtlasRect dirty;
        const bool changed = cache.TakeDirtyRegion(index, dirty);
        if (index < textures_.Size()) {
            if (changed) {
                const AtlasPixels source{texture.width, texture.height,
                                         text::FontAtlasBytesPerPixel(texture.content),
                                         texture.pixels};
                if (auto updated = UploadAtlasRegion(renderer_, textures_[index], source, dirty);
                    !updated) {
                    // 다음 Upload가 다시 올린다.
                    cache.RestoreDirtyRegion(index, dirty);
                    return updated;
                }
            }

            bytes += texture.pixels.Size();
            continue;
        }

        // 새 텍스처는 cache의 현재 화소를 초기 내용으로 만든다(바뀐 사각형 기록은 위에서 비웠다).
        auto created = renderer_.CreateTexture(DescOf(texture), texture.pixels);
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        if (auto added = textures_.TryPushBack(created.Value()); !added) {
            renderer_.ReleaseTexture(created.Value());
            return added;
        }

        bytes += texture.pixels.Size();
    }

    return Result<void>::Success();
}

void GlyphCacheTextures::Reset() noexcept {
    for (UiTextureId texture : textures_) {
        renderer_.ReleaseTexture(texture);
    }

    textures_.Clear();
    PublishCounters(0);
}

void GlyphCacheTextures::PublishCounters(uint64 bytes) noexcept {
    GlyphPages.Add(static_cast<int64>(textures_.Size()) - static_cast<int64>(publishedPages_));
    GlyphBytes.Add(static_cast<int64>(bytes) - static_cast<int64>(publishedBytes_));
    publishedPages_ = textures_.Size();
    publishedBytes_ = bytes;
}

UiTextureId GlyphCacheTextures::Resource(uint32 textureIndex) const noexcept {
    return textureIndex < textures_.Size() ? textures_[textureIndex] : UiTextureId{};
}

} // namespace rocks::ui
