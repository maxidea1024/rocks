#include <Plume/PlumeMakeCollectionStores.h>

#include "PlumeLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Plume/PlumeCollectionLayout.h>
#include <Plume/PlumeParameterCollection.generated.h>
#include <Plume/PlumeParameterCollection.h>
#include <Plume/PlumeParameterCollectionInstance.generated.h>
#include <Plume/PlumeParameterCollectionInstance.h>
#include <Plume/PlumeTypeRegistry.h>

namespace rocks {

namespace {

// 컬렉션 하나의 기본 저장소다(기본 인스턴스 입힘).
Result<SharedPtr<PlumeCollectionStore>> MakeDefaultStore(Allocator& allocator,
                                                         const PlumeParameterCollection& collection,
                                                         AssetId asset, ObjectRegistry& registry,
                                                         const ObjectAccessContext& access,
                                                         NamePool& names) noexcept {
    using Out = Result<SharedPtr<PlumeCollectionStore>>;
    auto layout = PlumeCollectionLayout::Make(allocator, collection, asset, names);
    if (!layout) {
        return Out::Failure(layout.Error());
    }

    for (const PlumeCollectionLayoutEntry& entry : layout.Value()->Entries()) {
        if (PlumeTypeRegistry::Layout(entry.type)->typeClass == PlumeTypeClass::DataPort) {
            Log::Error(LogPlume,
                       "Plume parameter collection {Collection} has data port {Name}; a host "
                       "without a World cannot make its port runtime",
                       asset, entry.name.View());
            return Out::Failure(ErrorCode::Unsupported);
        }
    }

    auto store = PlumeCollectionStore::Create(allocator, layout.Value());
    if (!store) {
        return store;
    }

    const ObjectHandle instanceHandle = collection.defaultInstance.Handle();
    if (instanceHandle.IsNull()) {
        return store;
    }

    auto borrowed = registry.Resolve<PlumeParameterCollectionInstance>(access, instanceHandle);
    if (!borrowed) {
        return Out::Failure(borrowed.Error());
    }

    auto instance = borrowed.Value().Get();
    if (!instance) {
        return Out::Failure(instance.Error());
    }

    // 기본 인스턴스가 다른 컬렉션을 가리키면 입히지 않는다(World 값과 같은 규칙 — 12.12.4절).
    const ObjectHandle owner = instance.Value()->collection.Handle();
    bool same = false;
    if (!owner.IsNull()) {
        auto ownerBorrow = registry.Resolve<PlumeParameterCollection>(access, owner);
        if (ownerBorrow) {
            auto ownerValue = ownerBorrow.Value().Get();
            same = ownerValue && ownerValue.Value() == &collection;
        }
    }

    if (!same) {
        Log::Warning(LogPlume,
                     "Plume parameter collection {Collection}: its default instance belongs to "
                     "another collection; its overrides are not applied",
                     asset);
        return store;
    }

    if (auto applied = store.Value()->ApplyOverrides(
            instance.Value()->overrides.View(), instance.Value()->overrideObjects.View(), names);
        !applied) {
        return Out::Failure(applied.Error());
    }

    // 기본값이라 반영 전 값이 따로 없다.
    (void)store.Value()->Publish();
    return store;
}

} // namespace

Result<void> PlumeMakeCollectionStores(Allocator& allocator,
                                       Span<const PlumeParameterCollection* const> collections,
                                       Span<const AssetId> assets, ObjectRegistry& registry,
                                       const ObjectAccessContext& access, NamePool& names,
                                       Array<SharedPtr<PlumeCollectionStore>>& out) noexcept {
    out.Clear();
    if (collections.Size() != assets.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < collections.Size(); ++index) {
        if (collections[index] == nullptr) {
            out.Clear();
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto store = MakeDefaultStore(allocator, *collections[index], assets[index], registry,
                                      access, names);
        if (!store) {
            out.Clear();
            return Result<void>::Failure(store.Error());
        }

        if (auto pushed = out.TryPushBack(Move(store.Value())); !pushed) {
            out.Clear();
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
