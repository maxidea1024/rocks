#include <ProductCookProcessors/PluginCookProcessors.h>

#include "ProductCookLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ProductCookProcessors/ProductCookProcessors.h>

ROCKS_DEFINE_HOST_SERVICE(rocks::PluginCookProcessorRegistry)

namespace rocks {

PluginCookProcessorSet::~PluginCookProcessorSet() = default;

void PluginCookProcessorSet::ReleaseTypes() noexcept {
}

PluginCookProcessorRegistry::PluginCookProcessorRegistry(Allocator& allocator) noexcept
    : sets_(allocator) {
}

Result<void> PluginCookProcessorRegistry::Add(StringView name, PluginCookProcessorFactory make,
                                              void* state) noexcept {
    return sets_.Add(name, make, state);
}

bool PluginCookProcessorRegistry::Remove(StringView name) noexcept {
    return sets_.Remove(name);
}

Result<void> PluginCookProcessorRegistry::RegisterAll(ProductCookProcessors& product,
                                                      CookProcessorTable& table) const noexcept {
    for (const auto& entry : sets_.Entries()) {
        auto made = entry.function(entry.state, product.pluginSets.GetAllocator());
        Result<void> registered = made ? product.pluginSets.TryPushBack(Move(made.Value()))
                                       : Result<void>::Failure(made.Error());
        if (registered) {
            registered =
                product.pluginSets[product.pluginSets.Size() - 1]->Register(product, table);
        }

        if (!registered) {
            Log::Error(LogProductCook,
                       "The cook processors of the plugin set {Set} could not be registered "
                       "({Error})",
                       entry.name, StringView(ErrorCodeName(registered.Error())));
            return registered;
        }
    }

    return Result<void>::Success();
}

Result<void> RegisterPluginCookProcessors(ModuleLoader& modules, ProductCookProcessors& product,
                                          CookProcessorTable& table) noexcept {
    const auto* sets = modules.Services().Find<PluginCookProcessorRegistry>();
    return sets != nullptr ? sets->RegisterAll(product, table) : Result<void>::Success();
}

} // namespace rocks
