#include <Core/Module/ModuleEntry.h>
#include <NetReplication/NetReplicationStats.h>

namespace rocks::net {
namespace {

// NetReplication 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.2절). 첫 호스트가 통계 블록을 만들기
// 전에 통계를 등록한다.
class NetReplicationModule final : public DefaultModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext&) noexcept override {
        return TryRegisterNetReplicationStats();
    }
};

} // namespace
} // namespace rocks::net

ROCKS_IMPLEMENT_MODULE(rocks::net::NetReplicationModule, NetReplication)
