#include "WorldSaveClientGuard.h"

#include "PendingWorldRestore.h"
#include "WorldSaveLog.h"

#include <WorldSave/WorldSaveEngineSubsystem.h>

namespace rocks {

WorldSubsystemType WorldSaveClientGuard::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<WorldSaveClientGuard>();
    type.name = "WorldSaveClientGuard";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<WorldSaveClientGuard>::TryMake(allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    type.shouldCreate = [](const void* owner) noexcept {
        return WorldSubsystemGameOnly(owner) && !static_cast<const World*>(owner)->HasAuthority();
    };
    return type;
}

Result<void> WorldSaveClientGuard::Initialize(World& world) noexcept {
    auto* saves = GetEngineSubsystem<WorldSaveEngineSubsystem>(world);
    if (saves != nullptr && (saves->IsRestoring() || saves->HasPendingState())) {
        Log::Warning(LogWorldSave,
                     "The restored world state is dropped because World {World} is a client; the "
                     "server decides the state",
                     world.Name());
        saves->CancelRestore();
    }

    return Result<void>::Success();
}

} // namespace rocks
