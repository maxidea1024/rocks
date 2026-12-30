#include <Core/Module/ModuleEntry.h>
#include <NetSocket/NetSocketStats.h>

namespace rocks::net {
namespace {

// NetSocket 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.2절). 첫 host가 통계 블록을 만들기 전에
// 소켓 통계를 등록한다.
class NetSocketModule final : public DefaultModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext&) noexcept override {
        return TryRegisterNetSocketStats();
    }
};

} // namespace
} // namespace rocks::net

ROCKS_IMPLEMENT_MODULE(rocks::net::NetSocketModule, NetSocket)
