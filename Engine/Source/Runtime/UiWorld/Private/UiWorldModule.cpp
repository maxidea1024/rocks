#include <Config/ConfigContext.h>
#include <Core/Module/ModuleEntry.h>
#include <UiWorld/InputIconSettings.h>

namespace rocks {

namespace {

// UiWorld 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.1절). 수명 동작은 없고, 입력 아이콘
// 설정(InputIconSettings·`ui.input.show_keys` — Docs/Design/UiToolkit 51.7절 UG3a 2항)은 호스트가
// 설정 파일을 읽기 전에 모든 모듈의 RegisterSettings를 부를 때 등록한다. 타입 등록은
// RegisterUiWorldTypes다.
class UiWorldModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return RegisterInputIconSettings(context);
    }
};

} // namespace

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::UiWorldModule, UiWorld)
