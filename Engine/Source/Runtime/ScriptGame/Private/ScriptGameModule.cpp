#include <Core/Module/ModuleEntry.h>
#include <ScriptGame/ScriptGameSubsystem.h>

namespace rocks {

namespace {

// ScriptGame 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.1절). `script.*` CVar는 HostSettings가
// 설정 파일을 읽기 전에 모든 모듈의 RegisterSettings를 부를 때 등록한다(34장 e-D5).
class ScriptGameModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return RegisterScriptGameSettings(context);
    }
};

} // namespace

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::ScriptGameModule, ScriptGame)
