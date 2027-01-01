#include <Config/ConfigContext.h>
#include <Core/Module/ModuleEntry.h>
#include <GameConsole/GameConsole.module.generated.h>
#include <GameConsole/GameConsoleModule.h>
#include <GameConsole/GameConsoleSettings.generated.h>
#include <GameConsole/GameConsoleSettings.h>

namespace rocks {

namespace {

// GameConsole 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.1절). 콘솔은 호스트가 만들므로 설정만
// 등록한다.
class GameConsoleModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return context.RegisterSettings<GameConsoleSettings>();
    }
};

} // namespace

Result<void> RegisterGameConsoleTypes(ModuleRegistration& registration) noexcept {
    return generated::GameConsole::RegisterModuleTypes(registration);
}

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::GameConsoleModule, GameConsole)
