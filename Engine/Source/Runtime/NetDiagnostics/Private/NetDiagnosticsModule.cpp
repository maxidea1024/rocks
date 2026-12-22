#include <Core/Module/ModuleEntry.h>
#include <NetDiagnostics/NetDiagnostics.h>

namespace rocks::net {
namespace {

// NetDiagnostics 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.1·3.10절). 시작할 일은 없고 콘솔
// 명령과 net.capture.* 설정만 등록한다.
class NetDiagnosticsModule final : public DefaultModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return RegisterNetDiagnosticsSettings(context);
    }
};

} // namespace
} // namespace rocks::net

ROCKS_IMPLEMENT_MODULE(rocks::net::NetDiagnosticsModule, NetDiagnostics)
