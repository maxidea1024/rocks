#include <PlantGraphTools/Graph/PlantGraphNodeRegistry.h>

// 문서 NamePool 위의 `Plant` 도메인 등록이다(Docs/Design/Foliage 15.4절).
namespace rocks::plant {

PlantGraphNodeRegistry::PlantGraphNodeRegistry(Allocator& allocator, NamePool& names) noexcept
    : names_(&names), registry_(allocator, names), catalog_(allocator) {
}

PlantGraphNodeRegistry::~PlantGraphNodeRegistry() noexcept {
    if (catalog_.IsRegistered()) {
        (void)catalog_.Unregister(registry_);
    }
}

Result<void> PlantGraphNodeRegistry::Initialize() noexcept {
    if (auto initialized = registry_.Initialize(); !initialized) {
        return initialized;
    }

    return catalog_.Register(registry_, ModuleLease());
}

} // namespace rocks::plant
