#include "CommandletCookProcessors.h"

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <MaterialCook/MaterialShaderBundles.h>

// 명령 실행 파일의 쿠킹 처리기 묶음이다(Docs/Design/RocksStrata 39장 STD212).
namespace rocks {

Result<void> PrepareCommandletCookProcessors(void* state,
                                             const commandlet_host::EditSession& session) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    CommandletCookProcessors& cook = *static_cast<CommandletCookProcessors*>(state);
    cook.processors.layout = &session.layout;
    cook.modules = session.context->modules;
    return Result<void>::Success();
}

Result<void> RegisterCommandletCookProcessors(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    CommandletCookProcessors& cook = *static_cast<CommandletCookProcessors*>(state);
    if (auto registered = RegisterProductCookProcessors(&cook.processors, table); !registered) {
        return registered;
    }

    if (cook.modules != nullptr) {
        if (auto registered = RegisterPluginCookProcessors(*cook.modules, cook.processors, table);
            !registered) {
            return registered;
        }
    }

    if (cook.binding) {
        return Result<void>::Success();
    }

    ProductCookProcessors& processors = cook.processors;
    auto binding = UniquePtr<MaterialCookRunBinding>::TryMake(
        processors.formats.GetAllocator(), MaterialCookShaderBundles(), &processors.bundles,
        &processors.rebuilder, processors.formats.View());
    if (!binding) {
        return Result<void>::Failure(binding.Error());
    }

    if (!binding.Value()->Bound()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    cook.binding = Move(binding.Value());
    return Result<void>::Success();
}

void ReleaseCommandletCookTypes(void* state) noexcept {
    ReleaseProductCookTypes(static_cast<CommandletCookProcessors*>(state)->processors);
}

} // namespace rocks
