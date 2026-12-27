#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>

namespace rocks {

AnimationDocumentNodeRegistry::~AnimationDocumentNodeRegistry() noexcept {
    if (catalog_.IsRegistered()) {
        (void)catalog_.Unregister(registry_);
    }
}

Result<void> AnimationDocumentNodeRegistry::Update() noexcept {
    if (!initialized_) {
        if (auto initialized = registry_.Initialize(); !initialized) {
            return initialized;
        }

        initialized_ = true;
    }

    return catalog_.IsRegistered() ? catalog_.Sync(registry_) : catalog_.Register(registry_);
}

} // namespace rocks
