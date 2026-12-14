#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
struct SyncChanges;
} // namespace rocks::config

// TextCatalog 설정 등록이다(Docs/Design/Localization 8.2절 — internationalization.culture).
namespace rocks::textcatalog {

// TextCatalog 모듈의 RegisterSettings가 부른다.
Result<void> RegisterTextCatalogSettings(config::ConfigContext& context) noexcept;

// Sync 변경 목록에 internationalization.culture가 있는지다(TextService::FollowCultureSetting —
// 8.3절 "설정 따르기").
bool IsCultureSettingChange(const config::SyncChanges& changes) noexcept;

} // namespace rocks::textcatalog
