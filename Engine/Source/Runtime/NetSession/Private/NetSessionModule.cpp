#include <Core/Module/ModuleEntry.h>
#include <NetSession/NetSessionSettings.h>
#include <NetSession/NetSessionStats.h>

namespace rocks::net {
namespace {

// NetSession 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.2절). 첫 세션이 통계 블록을 만들기 전에
// 통계를 등록한다.
class NetSessionModule final : public DefaultModuleImplementation {
public:
    // HostSettings가 설정 파일을 읽기 전에 부른다.
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return RegisterNetSessionSettings(context);
    }

    Result<void> Startup(ModuleStartContext&) noexcept override {
        return TryRegisterNetSessionStats();
    }
};

} // namespace
} // namespace rocks::net

ROCKS_IMPLEMENT_MODULE(rocks::net::NetSessionModule, NetSession)
