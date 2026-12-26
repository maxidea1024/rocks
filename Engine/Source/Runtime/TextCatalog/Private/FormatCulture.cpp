#include "FormatCulture.h"
#include "TextCatalogLog.h"

// 서식 언어 값 다루기의 구현이다(Docs/Design/Localization 8.8절 LZ10c).
namespace rocks::textcatalog {

Result<CultureTag> ParseFormatCulture(StringView culture) noexcept {
    auto tag = CultureTag::Parse(culture);
    if (!tag) {
        return tag;
    }

    if (IsPseudoCulture(tag.Value())) {
        return Result<CultureTag>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto expanded = ExpandCultureTag(tag.Value()); !expanded) {
        return Result<CultureTag>::Failure(expanded.Error());
    }

    return tag;
}

Result<StringView> ChooseOsFormatCulture(const TextService& service, StringView culture,
                                         OsFormatCultureUse use) noexcept {
    if (culture.IsEmpty()) {
        return Result<StringView>::Success(StringView());
    }

    if (auto tag = ParseFormatCulture(culture); !tag) {
        Log::Warning(LogTextCatalog,
                     "The OS format culture '{Culture}' cannot be used ({Error}); numbers and "
                     "dates follow the text culture",
                     culture, ErrorCodeName(tag.Error()));
        return Result<StringView>::Success(StringView());
    }

    if (use == OsFormatCultureUse::Any) {
        return Result<StringView>::Success(culture);
    }

    auto translated = service.HasTranslation(culture);
    if (!translated) {
        return Result<StringView>::Failure(translated.Error());
    }

    if (!translated.Value()) {
        // 게임이 그 언어를 내지 않은 것은 정상이다.
        Log::Info(LogTextCatalog,
                  "The OS format culture '{Culture}' has no translation; numbers and dates follow "
                  "the text culture",
                  culture);
        return Result<StringView>::Success(StringView());
    }

    return Result<StringView>::Success(culture);
}

} // namespace rocks::textcatalog
