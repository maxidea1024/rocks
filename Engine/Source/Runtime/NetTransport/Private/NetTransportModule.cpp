#include <Core/Module/ModuleEntry.h>
#include <NetTransport/NetTransportSettings.h>
#include <NetTransport/NetTransportStats.h>

namespace rocks::net {
namespace {

// NetTransport 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.2절). 첫 끝점이 통계 블록을 만들기
// 전에 전송 통계를 등록한다.
class NetTransportModule final : public DefaultModuleImplementation {
public:
    // HostSettings가 설정 파일을 읽기 전에 부른다.
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return RegisterNetTransportSettings(context);
    }

    Result<void> Startup(ModuleStartContext&) noexcept override {
        return TryRegisterNetTransportStats();
    }
};

} // namespace
} // namespace rocks::net

ROCKS_IMPLEMENT_MODULE(rocks::net::NetTransportModule, NetTransport)
