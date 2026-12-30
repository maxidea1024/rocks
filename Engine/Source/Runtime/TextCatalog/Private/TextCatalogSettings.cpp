#include "TextCatalogSettings.h"
#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <TextCatalog/StartupCulture.h>

// `internationalization.*` CVar 정의다(Docs/Design/Localization 8.2절). 처음 언어 고르기에서 읽고,
// 실행 중 바뀌면 TextService::FollowCultureSettings가 Sync 뒤 값을 비교해 다시
// 고른다(LZ3f2·LZ5e5a1).
namespace rocks::textcatalog {

namespace {

constinit CVar<String> CultureSettingVar =
    cvar::Var(CultureSettingName, "")
        .Help("Culture tag of the text language, such as ko or pt-BR. Empty uses the OS UI "
              "languages and then the source language. --culture= on the command line wins.")
        .UserSetting();

constinit CVar<String> FormatCultureSettingVar =
    cvar::Var(FormatCultureSettingName, "")
        .Help("Culture tag that formats numbers, currencies, dates, and times, such as de or "
              "en-GB. Empty uses the OS region when the game has its translation, and then the "
              "text language. --format-culture= on the command line wins.")
        .UserSetting();

} // namespace

Result<void> RegisterTextCatalogSettings(config::ConfigContext& context) noexcept {
    // 콘솔 이름 영역 `internationalization`을 더한다(기본 표에 없다 — EngineAssets의 `asset`과 같은
    // 방식). 이미 있으면(두 번째 등록) 그대로 쓴다 — 변수 등록도 같은 핸들이면 멱등이다.
    if (auto region = context.RegisterConsoleRegion(CultureSettingRegion);
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return context.Register(CultureSettingVar, FormatCultureSettingVar);
}

} // namespace rocks::textcatalog

namespace rocks {

StringView ReadCultureSetting() noexcept {
    return textcatalog::CultureSettingVar.Get();
}

Result<StringView> ReadCultureSetting(const config::ConfigContext& config,
                                      StringView name) noexcept {
    if (name.IsEmpty()) {
        return Result<StringView>::Failure(ErrorCode::InvalidArgument);
    }

    auto found = config.FindConsoleSetting(name);
    if (!found) {
        return Result<StringView>::Failure(found.Error());
    }

    const FieldValue& value = config.ConsoleValue(found.Value());
    if (value.kind != ValueKind::Utf8String) {
        return Result<StringView>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<StringView>::Success(value.string.View());
}

} // namespace rocks
