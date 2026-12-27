#include <Plume/RendererInfoPortBase.h>

// 렌더러 정보 포트 기반이다(Docs/Design/Plume/09-DataPorts/09.14-Pu8f3RendererInfoPorts.ko.md
// 9.14.1절).
namespace rocks {

RendererInfoPortBase::RendererInfoPortBase(Allocator& allocator) noexcept
    : PlumeDataPort(allocator) {
}

} // namespace rocks
