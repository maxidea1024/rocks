#include "TextCatalogSettings.h"
#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <TextCatalog/StartupCulture.h>

// `internationalization.*` 부팅 CVar 정의다(Docs/Design/Localization 8.2절). 처음 언어 고르기에서
// 한 번 읽는다(실행 중 언어 바꾸기는 TextService::SetCulture — LZ3f에서 설정과 잇는다).
namespace rocks::textcatalog {

namespace {

constinit BootCVar<String> CultureSettingVar =
    cvar::Boot(CultureSettingName, "")
        .Help("Culture tag of the text language, such as ko or pt-BR. Empty uses the OS UI "
              "languages and then the source language. --culture= on the command line wins.")
        .UserSetting();

} // namespace

Result<void> RegisterTextCatalogSettings(config::ConfigContext& context) noexcept {
    // 콘솔 이름 영역 `internationalization`을 더한다(기본 표에 없다 — EngineAssets의 `asset`과 같은
    // 방식). 이미 있으면(두 번째 등록) 그대로 쓴다 — 변수 등록도 같은 핸들이면 멱등이다.
    if (auto region = context.RegisterConsoleRegion(CultureSettingRegion);
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return context.Register(CultureSettingVar);
}

} // namespace rocks::textcatalog

namespace rocks {

StringView ReadCultureSetting() noexcept {
    return textcatalog::CultureSettingVar.Get();
}

} // namespace rocks
