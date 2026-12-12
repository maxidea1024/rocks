#include "TextCatalogSettings.h"
#include <Core/Module/ModuleEntry.h>

// TextCatalog 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 시작할 일은 없고(읽기는
// TextService — Docs/Design/Localization 8.1절), HostSettings가 설정 파일을 읽기 전에 모든 모듈의
// RegisterSettings를 부를 때 `internationalization.culture`를 등록한다(8.2절).
namespace rocks {

namespace {

class TextCatalogModule final : public DefaultModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return textcatalog::RegisterTextCatalogSettings(context);
    }
};

} // namespace

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::TextCatalogModule, TextCatalog)
