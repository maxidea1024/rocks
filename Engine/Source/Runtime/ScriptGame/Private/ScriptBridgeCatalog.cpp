#include <ScriptGame/ScriptBridgeCatalog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include "ScriptGameLog.h"

// 플러그인 bridge 목록이다(Docs/Design/ScriptRuntime/59-PluginBridges.ko.md).
ROCKS_DEFINE_HOST_SERVICE(rocks::ScriptBridgeCatalog)

namespace rocks {

ScriptSessionBridge::~ScriptSessionBridge() = default;

ScriptBridgeCatalog::ScriptBridgeCatalog(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator) {
}

ScriptBridgeCatalog::~ScriptBridgeCatalog() {
    for (const Entry& entry : entries_) {
        Log::Warning(LogScriptGame,
                     "The script bridge catalog is destroyed while module {Owner} still offers a "
                     "bridge",
                     entry.owner.View());
    }
}

Result<void> ScriptBridgeCatalog::Add(StringView owner, ScriptSessionBridgeCreate create) noexcept {
    if (owner.IsEmpty() || create == nullptr) {
        Log::Error(LogScriptGame,
                   "Module {Owner} offers a script bridge without a module name or create function",
                   owner);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const Entry& entry : entries_) {
        if (entry.owner.View() == owner) {
            Log::Error(LogScriptGame, "Module {Owner} already offers a script bridge", owner);
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    Entry entry(allocator_);
    if (auto copied = entry.owner.TryAssign(owner); !copied) {
        return copied;
    }

    entry.create = create;
    return entries_.TryPushBack(Move(entry));
}

void ScriptBridgeCatalog::Remove(StringView owner) noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].owner.View() == owner) {
            (void)entries_.TryRemoveAt(index);
            return;
        }
    }

    Log::Warning(LogScriptGame, "Module {Owner} offers no script bridge to withdraw", owner);
}

ScriptBridgeOffer::~ScriptBridgeOffer() {
    Withdraw();
}

Result<void> ScriptBridgeOffer::Offer(ScriptBridgeCatalog* catalog, StringView owner,
                                      ScriptSessionBridgeCreate create) noexcept {
    if (catalog_ != nullptr) {
        Log::Error(LogScriptGame,
                   "Module {Owner} offers its script bridge twice; withdraw the first offer first",
                   owner);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (catalog == nullptr) {
        Log::Error(LogScriptGame,
                   "Module {Owner} found no script bridge catalog; its Build.cs must depend on "
                   "ScriptGame",
                   owner);
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto added = catalog->Add(owner, create); !added) {
        return added;
    }

    catalog_ = catalog;
    owner_ = owner;
    return Result<void>::Success();
}

void ScriptBridgeOffer::Withdraw() noexcept {
    if (catalog_ != nullptr) {
        catalog_->Remove(owner_);
        catalog_ = nullptr;
        owner_ = StringView();
    }
}

} // namespace rocks
