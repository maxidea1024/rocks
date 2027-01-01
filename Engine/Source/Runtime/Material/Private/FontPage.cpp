#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Material/FontPage.h>
#include <Object/ObjectRegistry.h>

// 글꼴 파라미터의 페이지 고르기다(Docs/Design/MaterialSystem 6.15절 1항).
namespace rocks {

StringView FontPageIssueText(FontPageIssue issue) noexcept {
    switch (issue) {
    case FontPageIssue::None:
        return {};
    case FontPageIssue::MissingFont:
        return "no font is set";
    case FontPageIssue::NotPrebaked:
        return "the font draws its glyphs on demand and has no page textures";
    case FontPageIssue::PageOutOfRange:
        return "the font has no page with that number";
    case FontPageIssue::MissingPage:
        return "the page has no texture; reimport the font";
    }

    return {};
}

FontPage ResolveFontPage(const Font& font, int32 page) noexcept {
    FontPage result;
    if (font.cacheType != FontCacheType::Prebaked) {
        result.issue = FontPageIssue::NotPrebaked;
        return result;
    }

    const auto& pages = font.prebaked.pages;
    result.pageCount = static_cast<int32>(pages.Size());
    if (page < 0 || page >= result.pageCount) {
        result.issue = FontPageIssue::PageOutOfRange;
        return result;
    }

    result.texture = pages[static_cast<usize>(page)];
    if (result.texture.IsNull()) {
        result.issue = FontPageIssue::MissingPage;
    }

    return result;
}

Result<FontPage> ResolveFontPage(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle font, int32 page) noexcept {
    if (font.IsNull()) {
        FontPage missing;
        missing.issue = FontPageIssue::MissingFont;
        return Result<FontPage>::Success(missing);
    }

    auto lease = registry.Resolve<Font>(access, font);
    if (!lease) {
        return Result<FontPage>::Failure(lease.Error());
    }

    auto value = lease.Value().Get();
    return value ? Result<FontPage>::Success(ResolveFontPage(*value.Value(), page))
                 : Result<FontPage>::Failure(value.Error());
}

} // namespace rocks
