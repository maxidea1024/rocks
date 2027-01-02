#include "FoliageSpawnAssets.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Tools/FoliageTypeOpener.h"

#include <Core/Move.h>
#include <Core/Optional.h>
#include <Foliage/FoliageSpawner.generated.h>
#include <Foliage/FoliageSpawner.h>
#include <Foliage/FoliageType.generated.h>
#include <Foliage/FoliageType.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

Result<FoliageSpawnPlan>
FoliageSpawnAssets::ReadSpawner(const SoftObjectRef<FoliageSpawner>& spawner,
                                Array<SoftObjectRef<FoliageType>>& types) noexcept {
    using Out = Result<FoliageSpawnPlan>;
    auto source = opener_.Open(spawner.asset);
    if (!source) {
        return Out::Failure(source.Error());
    }

    ObjectAccessScope scope(source.Value().registry->OwnerAccess());
    Optional<FoliageSpawnPlan> plan;
    auto read = WithOpenFoliageType<FoliageSpawner>(
        source.Value(), [&](const FoliageSpawner& value) noexcept -> Result<void> {
            for (const SoftObjectRef<FoliageType>& type : value.foliageTypes) {
                auto copy = type.TryClone(FoliageAllocator());
                if (!copy) {
                    return Result<void>::Failure(copy.Error());
                }

                if (auto pushed = types.TryPushBack(Move(copy.Value())); !pushed) {
                    return pushed;
                }
            }

            auto made = FoliageSpawnPlan::Make(value);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            plan.Emplace(Move(made.Value()));
            return Result<void>::Success();
        });
    return read ? Out::Success(Move(*plan)) : Out::Failure(read.Error());
}

Result<FoliageSpawnTypeValues>
FoliageSpawnAssets::ReadValues(const SoftObjectRef<FoliageType>& type) noexcept {
    using Out = Result<FoliageSpawnTypeValues>;
    auto source = opener_.Open(type.asset);
    if (!source) {
        return Out::Failure(source.Error());
    }

    ObjectRegistry& registry = *source.Value().registry;
    ObjectAccessScope scope(registry.OwnerAccess());
    Optional<FoliageSpawnTypeValues> values;
    auto read = WithOpenFoliageType<FoliageType>(
        source.Value(), [&](const FoliageType& value) noexcept -> Result<void> {
            auto made = FoliageSpawnTypeValues::Capture(registry, registry.OwnerAccess(),
                                                        type.asset, value);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            values.Emplace(Move(made.Value()));
            return Result<void>::Success();
        });
    return read ? Out::Success(Move(*values)) : Out::Failure(read.Error());
}

Result<FoliagePaintType>
FoliageSpawnAssets::ReadPaint(const SoftObjectRef<FoliageType>& type) noexcept {
    using Out = Result<FoliagePaintType>;
    const UniquePtr<FoliagePaintReader>* known = readers_.Find(type.asset.value);
    if (known == nullptr) {
        auto made = UniquePtr<FoliagePaintReader>::TryMake(FoliageAllocator());
        if (!made) {
            return Out::Failure(made.Error());
        }

        if (auto added = readers_.Insert(type.asset.value, Move(made.Value())); !added) {
            return Out::Failure(added.Error());
        }

        known = readers_.Find(type.asset.value);
    }

    return (*known)->Read(world_, opener_, type);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
