#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontPageTextures.h"

#include "EditorFontLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <UiCore/Rendering/UiRenderer.h>

// Docs/Design/Font 17.7절.
namespace rocks::editor {

namespace {

namespace font_page_textures_file {

constexpr usize Rgba8Bytes = 4;
constexpr usize AlphaByte = 3;

// RGBA8의 알파만 앞에서부터 모은다. 자리가 겹쳐도 읽는 쪽이 늘 앞선다.
Result<void> KeepAlphaOnly(Array<uint8>& pixels) noexcept {
    const usize count = pixels.Size() / Rgba8Bytes;
    for (usize index = 0; index < count; ++index) {
        pixels[index] = pixels[index * Rgba8Bytes + AlphaByte];
    }

    return pixels.TryResize(count);
}

} // namespace font_page_textures_file

} // namespace

using namespace font_page_textures_file;

FontPageTextures::FontPageTextures(Allocator& allocator, const EditorPackageSet& packages,
                                   ui::UiRenderer& renderer) noexcept
    : allocator_(allocator), packages_(packages), renderer_(&renderer), entries_(allocator) {
}

FontPageTextures::~FontPageTextures() noexcept {
    Release();
}

Result<ui::UiTextureId> FontPageTextures::Load(const FontPageView& page,
                                               FontPageTextureUse use) noexcept {
    using Loaded = Result<ui::UiTextureId>;
    if (renderer_ == nullptr) {
        return Loaded::Failure(ErrorCode::NotReady);
    }

    if (page.texture.IsNull()) {
        return Loaded::Failure(ErrorCode::NotFound);
    }

    usize at = 0;
    while (at < entries_.Size() && !(entries_[at].asset == page.asset && entries_[at].use == use)) {
        ++at;
    }

    if (at == entries_.Size()) {
        if (auto added = entries_.TryPushBack(Entry{.asset = page.asset, .use = use}); !added) {
            return Loaded::Failure(added.Error());
        }
    } else if (entries_[at].pixels == page.pixels && entries_[at].shape == page.shape) {
        return entries_[at].error == ErrorCode::None ? Loaded::Success(entries_[at].texture)
                                                     : Loaded::Failure(entries_[at].error);
    }

    Entry& entry = entries_[at];
    ReleaseTexture(entry);
    entry.shape = page.shape;
    entry.pixels = page.pixels;
    const auto uploaded = Upload(page, use);
    entry.texture = uploaded ? uploaded.Value() : ui::NoUiTexture;
    entry.error = uploaded ? ErrorCode::None : uploaded.Error();
    if (!uploaded) {
        Log::Warning(LogEditorFont, "A font page could not be drawn ({Error})",
                     ErrorCodeName(uploaded.Error()));
        return Loaded::Failure(uploaded.Error());
    }

    return Loaded::Success(uploaded.Value());
}

Result<ui::UiTextureId> FontPageTextures::Upload(const FontPageView& page,
                                                 FontPageTextureUse use) noexcept {
    using Uploaded = Result<ui::UiTextureId>;
    Array<uint8> scratch(allocator_);
    const auto source = ReadFontPagePixels(packages_, page, scratch);
    if (!source) {
        return Uploaded::Failure(source.Error());
    }

    Array<uint8> pixels(allocator_);
    Result<void> converted = ConvertFontPageToRgba8(page.shape, source.Value(), pixels);
    if (converted && use == FontPageTextureUse::DistanceField) {
        converted = KeepAlphaOnly(pixels);
    }

    if (!converted) {
        return Uploaded::Failure(converted.Error());
    }

    // 마스크 페이지의 색은 흰색이라 sRGB로 읽어도 그대로다.
    const bool isField = use == FontPageTextureUse::DistanceField;
    return renderer_->CreateTexture(
        {.width = page.shape.width,
         .height = page.shape.height,
         .format = isField ? ui::UiTextureFormat::R8 : ui::UiTextureFormat::Rgba8Srgb,
         .usage = ui::UiTextureUsage::Static,
         .sampling = isField ? ui::UiTextureSampling::Mask : ui::UiTextureSampling::Image},
        pixels.View());
}

void FontPageTextures::ReleaseTexture(Entry& entry) noexcept {
    if (renderer_ != nullptr && entry.texture != ui::NoUiTexture) {
        renderer_->ReleaseTexture(entry.texture);
    }

    entry.texture = ui::NoUiTexture;
}

void FontPageTextures::Keep(Span<const FontPageView> pages) noexcept {
    for (usize index = entries_.Size(); index-- > 0;) {
        bool isUsed = false;
        for (const FontPageView& page : pages) {
            isUsed = isUsed || (!page.texture.IsNull() && page.asset == entries_[index].asset);
        }

        if (!isUsed) {
            ReleaseTexture(entries_[index]);
            (void)entries_.TryRemoveAt(index);
        }
    }
}

void FontPageTextures::Release() noexcept {
    for (Entry& entry : entries_) {
        ReleaseTexture(entry);
    }

    entries_.Clear();
    renderer_ = nullptr;
}

usize FontPageTextures::Count() const noexcept {
    usize count = 0;
    for (const Entry& entry : entries_) {
        count += entry.texture != ui::NoUiTexture ? 1 : 0;
    }

    return count;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
