// World가 쓰는 grass 종류의 읽기(Docs/Design/Terrain 6.8.4절).
#include <AssetRuntime/AssetManager.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Grass/TerrainGrassType.generated.h>
#include <Terrain/Grass/TerrainGrassType.h>
#include <Terrain/Grass/TerrainGrassTypeSource.h>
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
    auto open = ReadOpen(id);
    Result<void> stored = open ? Result<void>::Success() : Result<void>::Failure(open.Error());
    if (open && !open.Value()) {
        Request(world, *record, ready);
        return record;
    }

    if (open) {
        stored = SetGrassValues(*record, Move(open.Value()));
        record->isOpen = stored.IsOk();
    }

    if (!stored) {
        record->state = TerrainGrassTypeState::Failed;
        Log::Warning(terrain::LogTerrain,
                     "Terrain grass type {Asset} is open but could not be read, so its grass is "
                     "not placed: {Error}",
                     id, ErrorCodeName(stored.Error()));
    }

    return record;
}

void TerrainGrassTypeCache::Request(World& world, TerrainGrassTypeRecord& record,
                                    ComponentAssetReadyFn ready) noexcept {
    auto* loader = world.GetSubsystem<ComponentAssetLoader>();
    // 영구 Level의 handle을 요청의 주인으로 쓴다: 컴포넌트가 아니라 World 하나의 요청이다. 거둔
    // 요청의 늦은 통지가 새 요청의 것으로 보이지 않게 자리 번호를 다시 쓰지 않는다.
    record.slot = nextSlot_++;
    record.isOpen = false;
    Result<void> requested = loader != nullptr
                                 ? loader->Request(world.PersistentLevel(), record.slot, record.id,
                                                   GeneratedType<TerrainGrassType>::Id(), ready)
                                 : Result<void>::Failure(ErrorCode::Unsupported);
    if (!requested) {
        record.state = TerrainGrassTypeState::Failed;
        Log::Warning(terrain::LogTerrain,
                     "Terrain grass type {Asset} could not be requested, so its grass is not "
                     "placed: {Error}",
                     record.id, ErrorCodeName(requested.Error()));
    }
}

Result<SharedPtr<const TerrainGrassTypeValues>>
TerrainGrassTypeCache::ReadOpen(const AssetId& id) noexcept {
    using Read = Result<SharedPtr<const TerrainGrassTypeValues>>;
    if (source_ == nullptr) {
        return Read::Success(SharedPtr<const TerrainGrassTypeValues>());
    }

    auto copied = Read::Success(SharedPtr<const TerrainGrassTypeValues>());
    auto read = source_->Read(id, TerrainGrassTypeSource::Visitor::CreateLambda(
                                      [&copied](const TerrainGrassType& type) noexcept {
                                          copied = TerrainGrassTypeValues::TryCopy(type);
                                      }));
    return read ? Move(copied) : Read::Failure(read.Error());
}

bool TerrainGrassTypeCache::Receive(const ComponentAssetReady& ready) noexcept {
    TerrainGrassTypeRecord* record = Find(ready.asset);
    if (record == nullptr || record->slot != ready.slot || record->isOpen) {
        ready.loader->Release(ready.component, ready.slot);
        return false;
    }

    Result<void> stored = Result<void>::Success();
    if (auto read = ReadGrassType(ready); read) {
        if (record->state == TerrainGrassTypeState::Ready && record->values &&
            record->values->state == read.Value()->state) {
            // 다시 읽은 내용이 그대로다.
            ready.loader->Release(ready.component, ready.slot);
            return false;
        }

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

void TerrainGrassTypeCache::SetSource(TerrainGrassTypeSource* source) noexcept {
    if (source != source_) {
        source_ = source;
        MarkStale({});
    }
}

void TerrainGrassTypeCache::MarkStale(Span<const AssetId> ids) noexcept {
    for (UniquePtr<TerrainGrassTypeRecord>& record : records_) {
        bool isListed = ids.IsEmpty();
        for (const AssetId& id : ids) {
            isListed = isListed || id == record->id;
        }

        record->isStale = record->isStale || isListed;
        hasStale_ = hasStale_ || isListed;
    }
}

bool TerrainGrassTypeCache::Refresh(World& world, ComponentAssetReadyFn ready) noexcept {
    if (!hasStale_) {
        return false;
    }

    hasStale_ = false;
    bool isChanged = false;
    for (UniquePtr<TerrainGrassTypeRecord>& record : records_) {
        if (record->isStale) {
            record->isStale = false;
            isChanged = RefreshRecord(world, *record, ready) || isChanged;
        }
    }

    return isChanged;
}

bool TerrainGrassTypeCache::RefreshRecord(World& world, TerrainGrassTypeRecord& record,
                                          ComponentAssetReadyFn ready) noexcept {
    auto open = ReadOpen(record.id);
    if (open && !open.Value()) {
        // 닫힌 에셋이다. 편집을 버렸거나 저장된 내용이 바뀌었을 수 있어 저장된 것을 읽는다. 같은
        // 내용이면 Receive가 거른다.
        const bool wasFailed = record.state == TerrainGrassTypeState::Failed;
        if (wasFailed) {
            record.state = TerrainGrassTypeState::Loading;
        }

        Request(world, record, ready);
        // 실패를 다시 읽기 시작한 것도 알린다. 그러지 않으면 읽는 동안 실패로 남는다.
        return wasFailed || record.state == TerrainGrassTypeState::Failed;
    }

    const bool isSame = open && record.values && record.state == TerrainGrassTypeState::Ready &&
                        record.values->state == open.Value()->state;
    Result<void> stored = open ? Result<void>::Success() : Result<void>::Failure(open.Error());
    if (open && !isSame) {
        stored = SetGrassValues(record, Move(open.Value()));
    }

    if (!stored) {
        Log::Warning(terrain::LogTerrain,
                     "Terrain grass type {Asset} is open but could not be read; its grass keeps "
                     "the previous values: {Error}",
                     record.id, ErrorCodeName(stored.Error()));
        return false;
    }

    if (!record.isOpen) {
        // 저장된 에셋의 요청이 남았으면 거둔다. 늦게 온 통지는 isOpen을 보고 버린다.
        record.isOpen = true;
        if (auto* loader = world.GetSubsystem<ComponentAssetLoader>()) {
            loader->Release(world.PersistentLevel(), record.slot);
        }
    }

    return !isSame;
}

void TerrainGrassTypeCache::Clear(World& world) noexcept {
    if (auto* loader = world.GetSubsystem<ComponentAssetLoader>()) {
        for (const UniquePtr<TerrainGrassTypeRecord>& record : records_) {
            loader->Release(world.PersistentLevel(), record->slot);
        }
    }

    records_.Clear();
    hasStale_ = false;
}

} // namespace rocks
