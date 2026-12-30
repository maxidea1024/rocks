#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
} // namespace rocks::config

// TextCatalog 설정 등록이다(Docs/Design/Localization 8.2절 — internationalization.culture).
namespace rocks::textcatalog {

// TextCatalog 모듈의 RegisterSettings가 부른다.
ROCKS_TEXTCATALOG_API Result<void>
RegisterTextCatalogSettings(config::ConfigContext& context) noexcept;

} // namespace rocks::textcatalog
