#include <SoundGraphTools/SoundGraphNodeRegistry.h>

// 문서 NamePool 위의 Sound 도메인 등록이다(Docs/Design/AudioSystem 3.57.18절).
namespace rocks::soundgraph {

SoundGraphNodeRegistry::SoundGraphNodeRegistry(Allocator& allocator, NamePool& names) noexcept
    : names_(&names), registry_(allocator, names), catalog_(allocator) {
}

SoundGraphNodeRegistry::~SoundGraphNodeRegistry() noexcept {
    if (catalog_.IsRegistered()) {
        (void)catalog_.Unregister(registry_);
    }
}

Result<void> SoundGraphNodeRegistry::Initialize() noexcept {
    if (auto initialized = registry_.Initialize(); !initialized) {
        return initialized;
    }

    return catalog_.Register(registry_, ModuleLease());
}

} // namespace rocks::soundgraph
