#include "GameplayDebuggerLog.h"

#include <GameplayDebugger/GameplayDebuggerCatalog.h>
#include <GameplayDebugger/GameplayDebuggerCategoryOffer.h>
#include <ModuleLoader/HostServices.h>

namespace rocks {

GameplayDebuggerCategoryOffer::~GameplayDebuggerCategoryOffer() {
    Withdraw();
}

Result<void>
GameplayDebuggerCategoryOffer::Offer(HostServices& services, StringView owner,
                                     Span<const GameplayDebuggerCategoryType> types) noexcept {
    if (catalog_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto* const catalog = services.Find<GameplayDebuggerCatalog>();
    if (catalog == nullptr) {
        Log::Error(LogGameplayDebugger,
                   "Module {Module} found no gameplay debugger to offer its categories to", owner);
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto added = catalog->Add(owner, types); !added) {
        return added;
    }

    catalog_ = catalog;
    types_ = types;
    return Result<void>::Success();
}

void GameplayDebuggerCategoryOffer::Withdraw() noexcept {
    if (catalog_ != nullptr) {
        catalog_->Remove(types_);
        catalog_ = nullptr;
        types_ = {};
    }
}

} // namespace rocks
