#include <TextureGraphTools/TextureGraphNodeRegistry.h>

// 문서 NamePool 위의 `Texture` 도메인 등록이다(Docs/Design/TextureGraph.ko.md 4.2절).
namespace rocks::texturegraph {

TextureGraphNodeRegistry::TextureGraphNodeRegistry(Allocator& allocator, NamePool& names) noexcept
    : names_(&names), registry_(allocator, names), catalog_(allocator) {
}

TextureGraphNodeRegistry::~TextureGraphNodeRegistry() noexcept {
    if (catalog_.IsRegistered()) {
        (void)catalog_.Unregister(registry_);
    }
}

Result<void> TextureGraphNodeRegistry::Initialize() noexcept {
    if (auto initialized = registry_.Initialize(); !initialized) {
        return initialized;
    }

    return catalog_.Register(registry_, ModuleLease());
}

} // namespace rocks::texturegraph
