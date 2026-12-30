#include <Core/Module/ModuleEntry.h>
#include <ScriptDebug/ScriptDebugSubsystem.h>

namespace rocks {

namespace {

// ScriptDebug 모듈의 수명 객체다. 설정은 HostSettings가 설정 파일을 읽기 전에 등록한다.
class ScriptDebugModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return RegisterScriptDebugSettings(context);
    }
};

} // namespace

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::ScriptDebugModule, ScriptDebug)
