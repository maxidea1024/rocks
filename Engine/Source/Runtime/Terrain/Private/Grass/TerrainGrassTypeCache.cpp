// World가 쓰는 grass 종류의 읽기(Docs/Design/Terrain 6.8.4절).
#include <AssetRuntime/AssetManager.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Grass/TerrainGrassType.generated.h>
#include <Terrain/Grass/TerrainGrassType.h>
#include <World/World.h>

#include "../TerrainLog.h"
#include "TerrainGrassTypeCache.h"

namespace rocks {

namespace {

// 통지에 온 에셋의 값을 옮긴다.
Result<SharedPtr<const TerrainGrassTypeValues>>
ReadGrassType(const ComponentAssetReady& ready) noexcept {
    using Read = Result<SharedPtr<const TerrainGrassTypeValues>>;
    if (ready.lease == nullptr) {
        return Read::Failure(ready.error);
    }

    ErrorCode error = ErrorCode::NotFound;
    SharedPtr<const TerrainGrassTypeValues> values;
    auto opened = ready.manager->With(*ready.lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = ready.manager->Registry();
        auto type = registry.Resolve<TerrainGrassType>(registry.OwnerAccess(), object);
        if (!type) {
            error = type.Error();
            return;
        }

        auto borrowed = type.Value().Get();
        if (!borrowed) {
            error = borrowed.Error();
            return;
        }

        auto copied = TerrainGrassTypeValues::TryCopy(*borrowed.Value());
        if (!copied) {
            error = copied.Error();
            return;
        }

        values = Move(copied.Value());
    });
    if (!opened) {
        return Read::Failure(opened.Error());
    }

    return values ? Read::Success(Move(values)) : Read::Failure(error);
}

// record의 값을 넣는다. 실패하면 record가 바뀌지 않는다.
Result<void> SetGrassValues(TerrainGrassTypeRecord& record,
                            SharedPtr<const TerrainGrassTypeValues> values) noexcept {
    Array<TerrainGrassTypeRecord::Variety> varieties(TerrainAllocator());
    if (auto sized = varieties.TryResize(values->varieties.Size()); !sized) {
        return sized;
    }

    record.varieties = Move(varieties);
    record.values = Move(values);
    record.state = TerrainGrassTypeState::Ready;
    return Result<void>::Success();
}

} // namespace

TerrainGrassTypeRecord* TerrainGrassTypeCache::Find(const AssetId& id) noexcept {
    for (UniquePtr<TerrainGrassTypeRecord>& record : records_) {
        if (record->id == id) {
            return record.Get();
        }
    }

    return nullptr;
}

Result<TerrainGrassTypeRecord*> TerrainGrassTypeCache::Add(const AssetId& id) noexcept {
    auto made = UniquePtr<TerrainGrassTypeRecord>::TryMake(TerrainAllocator());
    if (!made) {
        return Result<TerrainGrassTypeRecord*>::Failure(made.Error());
    }

    TerrainGrassTypeRecord* record = made.Value().Get();
    record->id = id;
    if (auto added = records_.TryPushBack(Move(made.Value())); !added) {
        return Result<TerrainGrassTypeRecord*>::Failure(added.Error());
    }

    // 거둔 요청의 늦은 통지가 새 항목의 것으로 보이지 않게 자리 번호를 다시 쓰지 않는다.
    record->slot = nextSlot_++;
    return Result<TerrainGrassTypeRecord*>::Success(record);
}

TerrainGrassTypeRecord* TerrainGrassTypeCache::Acquire(World& world, const AssetId& id,
                                                       ComponentAssetReadyFn ready) noexcept {
    if (TerrainGrassTypeRecord* found = Find(id)) {
        return found;
    }

    auto added = Add(id);
    if (!added) {
        return nullptr;
    }

    TerrainGrassTypeRecord* record = added.Value();
    auto* loader = world.GetSubsystem<ComponentAssetLoader>();
    // 영구 Level의 handle을 요청의 주인으로 쓴다: 컴포넌트가 아니라 World 하나의 요청이다.
    Result<void> requested = loader != nullptr
                                 ? loader->Request(world.PersistentLevel(), record->slot, id,
                                                   GeneratedType<TerrainGrassType>::Id(), ready)
                                 : Result<void>::Failure(ErrorCode::Unsupported);
    if (!requested) {
        record->state = TerrainGrassTypeState::Failed;
        Log::Warning(terrain::LogTerrain,
                     "Terrain grass type {Asset} could not be requested, so its grass is not "
                     "placed: {Error}",
                     id, ErrorCodeName(requested.Error()));
    }

    return record;
}

bool TerrainGrassTypeCache::Receive(const ComponentAssetReady& ready) noexcept {
    TerrainGrassTypeRecord* record = Find(ready.asset);
    if (record == nullptr || record->slot != ready.slot || record->edited) {
        ready.loader->Release(ready.component, ready.slot);
        return false;
    }

    Result<void> stored = Result<void>::Success();
    if (auto read = ReadGrassType(ready); read) {
        stored = SetGrassValues(*record, Move(read.Value()));
    } else {
        stored = Result<void>::Failure(read.Error());
    }

    if (!stored) {
        record->state = TerrainGrassTypeState::Failed;
        Log::Warning(terrain::LogTerrain,
                     "Terrain grass type {Asset} could not be read, so its grass is not placed: "
                     "{Error}",
                     ready.asset, ErrorCodeName(stored.Error()));
    }

    // 값을 옮겼으므로 에셋을 붙들지 않는다.
    ready.loader->Release(ready.component, ready.slot);
    return true;
}

Result<void> TerrainGrassTypeCache::Update(const AssetId& id,
                                           const TerrainGrassType& type) noexcept {
    auto values = TerrainGrassTypeValues::TryCopy(type);
    if (!values) {
        return Result<void>::Failure(values.Error());
    }

    TerrainGrassTypeRecord* record = Find(id);
    if (record == nullptr) {
        auto added = Add(id);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        record = added.Value();
    }

    auto stored = SetGrassValues(*record, Move(values.Value()));
    if (stored) {
        record->edited = true;
    }

    return stored;
}

void TerrainGrassTypeCache::Clear(World& world) noexcept {
    if (auto* loader = world.GetSubsystem<ComponentAssetLoader>()) {
        for (const UniquePtr<TerrainGrassTypeRecord>& record : records_) {
            loader->Release(world.PersistentLevel(), record->slot);
        }
    }

    records_.Clear();
}

} // namespace rocks
