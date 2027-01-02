#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Engine/Engine.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <StaticLighting/LevelLightingSearch.h>
#include <StaticLightingWorld/ComponentLightBakeKey.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>
#include <StaticLightingWorld/LightBakeInstanceQuery.h>
#include <StaticLightingWorld/LightingValidityProvider.h>
#include <StaticLightingWorld/LightingValidityTable.h>
#include "LevelLightingRegistryInternal.h"

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::LevelLightingRegistry)

// 레벨 조명 자료 등록부다(Docs/Design/Ignis 14.6.8절). 자료 읽기는 LevelLightingRegistryLoad.cpp,
// 유효성 판정은 LevelLightingRegistryValidity.cpp, 굽는 중의 미리보기는
// LevelLightingRegistryPreview.cpp에 있다.
namespace rocks {

LevelLightingRegistry::LevelLightingRegistry(Allocator& allocator) noexcept
    : allocator_(allocator), data_(allocator), dataByLevel_(allocator), instanceLevels_(allocator),
      embeddedInstances_(allocator), listeners_(allocator)
#if ROCKS_WITH_EDITOR_DATA
      ,
      lightComponents_(allocator), previewPublishes_(allocator)
#endif
{
}

LevelLightingRegistry::~LevelLightingRegistry() {
    // Initialize가 실패했거나 Deinitialize 없이 파괴되는 경우도 통지 창을 닫는다.
    if (inbox_) {
        inbox_->owner = nullptr;
    }
}

WorldSubsystemType LevelLightingRegistry::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<LevelLightingRegistry>();
    type.name = "LevelLightingRegistry";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<LevelLightingRegistry>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    return type;
}

Result<void> LevelLightingRegistry::Initialize(World& world) noexcept {
    auto inbox = SharedPtr<Inbox>::TryMake(allocator_);
    if (!inbox) {
        return Result<void>::Failure(inbox.Error());
    }

    inbox_ = Move(inbox.Value());
    inbox_->owner = this;
    world_ = &world;
    if (auto* assets = GetEngineSubsystem<EngineAssetsSubsystem>(world)) {
        manager_ = &assets->Manager();
    } else {
        // 에디터 편집 World의 에셋 원천은 바깥 조회 창에 있다(EngineRuntime 33장).
        manager_ =
            static_cast<AssetManager*>(world.FindOuterSubsystem(SubsystemKeyOf<AssetManager>()));
    }

    if (auto added = world.AddLevelListener(&LevelLightingRegistry::OnLevel, this); !added) {
        return added;
    }

    listening_ = true;
    // 이미 편입된 Level을 훑는다(파괴 대기 Level은 Removing이 지났다). 훑는 동안 Level 목록은
    // 바뀌지 않는다(등록부는 World 구조를 바꾸지 않는다).
    world.ForEachLevel([this, &world](ObjectHandle level) noexcept {
        auto pending = world.IsLevelPendingDestroy(level);
        if (pending && !pending.Value()) {
            Track(level);
        }
    });
    return Result<void>::Success();
}

void LevelLightingRegistry::Deinitialize(World& world) noexcept {
    if (listening_) {
        (void)world.RemoveLevelListener(&LevelLightingRegistry::OnLevel, this);
        listening_ = false;
    }

    closed_ = true;
    if (inbox_) {
        inbox_->owner = nullptr;
    }

    // 티켓을 놓으면 AssetManager가 다음 Pump에 Cancelled를 보내지만 inbox가 닫혀 무동작이다.
    dataByLevel_.Clear();
    data_.Clear();
    instanceLevels_.Clear();
    embeddedInstances_.Clear();
#if ROCKS_WITH_EDITOR_DATA
    lightComponents_.Clear();
    lightComponentsBuilt_ = false;
    EndPreview();
#endif
    stats_.registered = 0;
    stats_.pending = 0;
}

Result<void> LevelLightingRegistry::BindManager(AssetManager& manager) noexcept {
    // 알림 안에서 자료를 올리면 알리던 자료의 자리가 바뀐다.
    if (notifying_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (manager_ == &manager) {
        return Result<void>::Success();
    }

    if (manager_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    manager_ = &manager;
    // 묶이기를 기다리던 자료를 요청한다. Start가 올리면 그 자료는 배열 끝으로 가므로 handle로 다시
    // 찾는다.
    Array<ObjectHandle> waiting(allocator_);
    for (usize index = 0; index < data_.Size(); ++index) {
        if (data_[index]->state == DataState::Unbound &&
            !waiting.TryPushBack(data_[index]->level)) {
            // 할당 실패면 남은 자료는 다음 편입 때까지 기다리지 않고 올리지 못한 것으로 둔다.
            Drop(*data_[index], ErrorCode::OutOfMemory);
        }
    }

    for (const ObjectHandle level : waiting) {
        if (LevelData* data = FindData(level);
            data != nullptr && data->state == DataState::Unbound) {
            Start(*data);
        }
    }

    return Result<void>::Success();
}

bool LevelLightingRegistry::FindInstanceIn(const LevelData* data, const LightBakeKey& key,
                                           uint32 lod, LightmapInstanceFound& found) noexcept {
    if (data == nullptr || data->state != DataState::Registered) {
        return false;
    }

    const LightmapInstanceEntry* entry = FindLightmapInstance(data->Instances(), key, lod);
    if (entry == nullptr) {
        return false;
    }

    found.level = data->level;
    found.entry = entry;
    found.lease = &data->Lease();
    found.serial = data->registration;
    const Span<const LightingAtlasTextures> atlases = data->Atlases();
    if (entry->atlas >= 0 && static_cast<usize>(entry->atlas) < atlases.Size()) {
        found.atlas = &atlases[static_cast<usize>(entry->atlas)];
    }

    return true;
}

LightmapInstanceFound LevelLightingRegistry::FindInstance(const LightBakeKey& key,
                                                          uint32 lod) const noexcept {
    LightmapInstanceFound found;
    for (usize index = 0; index < data_.Size(); ++index) {
        if (FindInstanceIn(data_[index].Get(), key, lod, found)) {
            break;
        }
    }

    return found;
}

LightmapInstanceFound LevelLightingRegistry::FindInstanceFor(ObjectHandle component,
                                                             const LightBakeKey& key,
                                                             uint32 lod) const noexcept {
    LightmapInstanceFound found;
    const auto own = world_->GetActorLevel(world_->GetOwningActor(component));
    if ((own && FindInstanceIn(FindData(own.Value()), key, lod, found)) ||
        FindInstanceIn(FindData(world_->MainLevel()), key, lod, found)) {
        return found;
    }

    // 다른 셀의 몫에는 이 컴포넌트의 항목이 없다(쿠킹이 항목을 그 물체의 셀이나 주 몫에만 넣는다).
    for (usize index = 0; index < data_.Size(); ++index) {
        if (!data_[index]->isCell && FindInstanceIn(data_[index].Get(), key, lod, found)) {
            break;
        }
    }

    return found;
}

LightBakeLightFound LevelLightingRegistry::FindLight(const LightBakeKey& key) const noexcept {
    LightBakeLightFound found;
    for (usize index = 0; index < data_.Size(); ++index) {
        const LevelData& data = *data_[index];
        // 광원 항목은 셀에 나누지 않는다(Docs/Design/Ignis 14.17.2절 IGD111).
        if (data.isCell || data.state != DataState::Registered) {
            continue;
        }

        if (const LightBakeLightEntry* entry = FindBakedLight(data.Lights(), key);
            entry != nullptr) {
            found.level = data.level;
            found.entry = entry;
            found.lease = &data.Lease();
            found.serial = data.registration;
            return found;
        }
    }

    return found;
}

bool LevelLightingRegistry::IsMainData(const LevelData& data) const noexcept {
    return !data.isCell && world_ != nullptr && world_->MainLevel() == data.level;
}

VolumeLightmapFound LevelLightingRegistry::FindVolumeIn(const LevelData& data,
                                                        const Guid& levelInstance) const noexcept {
    VolumeLightmapFound found;
    if (data.state != DataState::Registered) {
        return found;
    }

    found.entry = FindVolumeLightmap(data.Volumes(), levelInstance);
    if (found.entry == nullptr) {
        return found;
    }

    found.level = data.level;
    found.dataLevel = data.level;
    found.lease = &data.Lease();
    found.serial = data.registration;
    found.isBase = levelInstance == Guid{} && IsMainData(data);
    found.isCell = data.isCell;
    if (data.part != nullptr && !data.part->Part().packedVolume.IsEmpty()) {
        found.packed = &data.part->Part().packedVolume;
    }

    return found;
}

VolumeLightmapFound LevelLightingRegistry::FindVolume(ObjectHandle level) const noexcept {
    VolumeLightmapFound found;
    // 셀은 수백 개일 수 있어 목록을 훑기 전에 해시로 찾는다.
    if (const LevelData* data = FindData(level);
        data != nullptr && data->state == DataState::Registered) {
        found = FindVolumeIn(*data, Guid{});
        if (found.IsFound() || !data->isCell) {
            return found;
        }
    }

    const usize instance = FindInstanceLevelIndex(level);
    if (instance == LevelLightingNoIndex) {
        return found;
    }

    // 벽돌이 없는 셀은 주 Level의 볼륨에 든다.
    if (instanceLevels_[instance].isCell) {
        found = world_ != nullptr ? FindVolume(world_->MainLevel()) : found;
        found.level = found.IsFound() ? level : ObjectHandle{};
        found.isBase = false;
        return found;
    }

    const Guid guid = instanceLevels_[instance].guid;
    for (usize index = 0; index < data_.Size(); ++index) {
        if (data_[index]->isCell) {
            continue;
        }

        found = FindVolumeIn(*data_[index], guid);
        if (found.IsFound()) {
            found.level = level;
            break;
        }
    }

    return found;
}

VolumeLightmapFound LevelLightingRegistry::FindVolume(const VolumeLightmapKey& key) const noexcept {
    const LevelData* data = FindData(key.level);
    const bool isEmbedded = data != nullptr && IsMainData(*data) && key.levelInstance != Guid{} &&
                            embeddedInstances_.Contains(key.levelInstance);
    const VolumeLightmapFound found =
        isEmbedded ? FindVolumeIn(*data, key.levelInstance) : FindVolume(key.level);
    return found.IsFound() && found.Key() == key ? found : VolumeLightmapFound{};
}

Result<void> LevelLightingRegistry::SetEmbeddedInstances(Span<const Guid> instances) noexcept {
    Array<Guid> copied(allocator_);
    if (auto appended = copied.TryAppend(instances); !appended) {
        return appended;
    }

    embeddedInstances_ = Move(copied);
    ++volumeRevision_;
    return Result<void>::Success();
}

LightmapInstanceFound LevelLightingRegistry::FindValidInstance(ObjectHandle component,
                                                               uint32 lod) noexcept {
    if (world_ == nullptr) {
        return LightmapInstanceFound{};
    }

    auto key = MakeLightBakeKey(*world_, allocator_, component);
    return key ? FindValidEntry(component, key.Value(), lod, nullptr) : LightmapInstanceFound{};
}

LightmapInstanceFound
LevelLightingRegistry::FindValidInstances(const LightBakeInstanceQuery& query) noexcept {
    if (world_ == nullptr) {
        return LightmapInstanceFound{};
    }

    auto ref = world_->MakeEntityRef(allocator_, query.component);
    if (!ref) {
        return LightmapInstanceFound{};
    }

    const StringView path = ref.Value().subPath.View();
    const LightBakeKey key = query.group.HasValue()
                                 ? MakeLightBakeKey(ref.Value().entity, path, query.group.Value())
                                 : MakeLightBakeKey(ref.Value().entity, path);
    return FindValidEntry(query.component, key, 0, &query);
}

LightmapInstanceFound LevelLightingRegistry::FindValidEntry(
    ObjectHandle component, const LightBakeKey& key, uint32 lod,
    [[maybe_unused]] const LightBakeInstanceQuery* query) noexcept {
    LightmapInstanceFound found = FindInstanceFor(component, key, lod);
#if ROCKS_WITH_EDITOR_DATA
    const LevelData* data = found.IsFound() ? FindData(found.level) : nullptr;
    if (data != nullptr && data->isOutdated) {
        return LightmapInstanceFound{};
    }

    LightingValidityProvider* provider = GetLightingValidityProvider();
    if (provider == nullptr || !found.IsFound()) {
        return found;
    }

    const LightingValidityTable* table =
        data != nullptr ? FindUsableTable(*provider, *data) : nullptr;
    const LightmapInstanceEntry* judged =
        table != nullptr ? table->FindInstance(key, lod) : nullptr;
    if (judged == nullptr) {
        return found;
    }

    const bool isValid = query != nullptr ? provider->AreInstancesValid(*world_, *query, *judged)
                                          : provider->IsInstanceValid(*world_, component, *judged);
    if (!isValid || !AreLightsValid(*provider, *table, judged->relevantStaticLights.View())) {
        return LightmapInstanceFound{};
    }
#endif
    return found;
}

LightBakeLightFound LevelLightingRegistry::FindValidLight(ObjectHandle lightComponent) noexcept {
    if (world_ == nullptr) {
        return LightBakeLightFound{};
    }

    auto key = MakeLightBakeKey(*world_, allocator_, lightComponent);
    if (!key) {
        return LightBakeLightFound{};
    }

    LightBakeLightFound found = FindLight(key.Value());
#if ROCKS_WITH_EDITOR_DATA
    LevelData* data = found.IsFound() ? FindData(found.level) : nullptr;
    if (data != nullptr && data->isOutdated) {
        return LightBakeLightFound{};
    }

    LightingValidityProvider* provider = GetLightingValidityProvider();
    if (provider == nullptr || !found.IsFound()) {
        return found;
    }

    // 관련 광원 판정과 같은 답이어야 동적 직접광과 구운 직접광이 겹치지 않는다.
    if (data != nullptr &&
        !IsLightEntryValid(*provider, *data,
                           static_cast<usize>(found.entry - data->Lights().Data()))) {
        return LightBakeLightFound{};
    }
#endif
    return found;
}

VolumeLightmapFound LevelLightingRegistry::FindValidVolume(ObjectHandle level) noexcept {
    return JudgeVolume(FindVolume(level));
}

VolumeLightmapFound LevelLightingRegistry::FindValidVolume(const VolumeLightmapKey& key) noexcept {
    return JudgeVolume(FindVolume(key));
}

VolumeLightmapFound LevelLightingRegistry::JudgeVolume(const VolumeLightmapFound& found) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    const LevelData* data = found.IsFound() ? FindData(found.dataLevel) : nullptr;
    if (data != nullptr && data->isOutdated) {
        return VolumeLightmapFound{};
    }

    LightingValidityProvider* provider = GetLightingValidityProvider();
    if (provider == nullptr || !found.IsFound() || world_ == nullptr) {
        return found;
    }

    const LightingValidityTable* table =
        data != nullptr ? FindUsableTable(*provider, *data) : nullptr;
    const VolumeLightmapEntry* judged =
        table != nullptr ? table->FindVolume(found.entry->levelInstance) : nullptr;
    if (judged != nullptr &&
        !AreLightsValid(*provider, *table, judged->data.includedStaticLights.View())) {
        return VolumeLightmapFound{};
    }
#endif
    return found;
}

Result<void> LevelLightingRegistry::AddChangeListener(LevelLightingChangeListener listener,
                                                      void* owner) noexcept {
    if (listener == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (notifying_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    for (const ChangeListenerEntry& entry : listeners_) {
        if (entry.listener == listener && entry.owner == owner) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return listeners_.TryPushBack(ChangeListenerEntry{listener, owner});
}

Result<void> LevelLightingRegistry::RemoveChangeListener(LevelLightingChangeListener listener,
                                                         void* owner) noexcept {
    if (notifying_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    for (usize index = 0; index < listeners_.Size(); ++index) {
        if (listeners_[index].listener == listener && listeners_[index].owner == owner) {
            return listeners_.TryRemoveAt(index);
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

bool LevelLightingRegistry::IsRegistered(ObjectHandle level) const noexcept {
    const LevelData* data = FindData(level);
    return data != nullptr && data->state == DataState::Registered;
}

bool LevelLightingRegistry::IsPending(ObjectHandle level) const noexcept {
    const LevelData* data = FindData(level);
    return data != nullptr && IsWaiting(data->state);
}

bool LevelLightingRegistry::IsWaiting(DataState state) noexcept {
    return state == DataState::Unbound || state == DataState::Requested;
}

void LevelLightingRegistry::LeaveWaiting(const LevelData& data) noexcept {
    if (IsWaiting(data.state)) {
        --stats_.pending;
    }
}

LevelLightingRegistryStats LevelLightingRegistry::Stats() const noexcept {
    LevelLightingRegistryStats stats = stats_;
#if ROCKS_WITH_EDITOR_DATA
    for (usize index = 0; index < data_.Size(); ++index) {
        const LevelData& data = *data_[index];
        const bool isAwaited = data.isOutdated && data.outdatedUpdates <= MaxOutdatedUpdates;
        stats.outdated += isAwaited ? 1 : 0;
    }
#endif
    return stats;
}

bool LevelLightingRegistry::IsOutdated(uint64 serial) const noexcept {
#if ROCKS_WITH_EDITOR_DATA
    for (usize index = 0; index < data_.Size(); ++index) {
        const LevelData& data = *data_[index];
        if (data.state == DataState::Registered && data.registration == serial) {
            return data.isOutdated;
        }
    }
#else
    (void)serial;
#endif
    return false;
}

void LevelLightingRegistry::OnLevel(void* owner, World& world, ObjectHandle level,
                                    LevelChange change) noexcept {
    (void)world;
    // 자료는 Adopted에서 이미 올렸다. 배치를 펼친 것은 조명 자료를 바꾸지 않는다.
    if (change == LevelChange::AdoptionFinished) {
        return;
    }

    auto* registry = static_cast<LevelLightingRegistry*>(owner);
#if ROCKS_WITH_EDITOR_DATA
    // 자료가 없는 Level도 광원과 bakedLevels 판정에 든다.
    registry->levelsChanged_ = true;
#endif
    switch (change) {
    case LevelChange::Adopted:
        registry->Track(level);
        break;
    case LevelChange::Removing:
        registry->Untrack(level);
        break;
    case LevelChange::LightingDataChanged:
        registry->Reload(level);
        break;
    case LevelChange::AdoptionFinished:
        break;
    }
}

void LevelLightingRegistry::Track(ObjectHandle level) noexcept {
    if (closed_ || world_ == nullptr) {
        return;
    }

    auto instance = world_->GetLevelInstanceGuid(level);
    if (!instance) {
        return;
    }

    auto carried = world_->GetLevelLightingPayload(level);
    SharedPtr<const LevelLightingPayload> part;
    if (carried) {
        part = Move(carried.Value());
    }

    // Level 인스턴스와 스트리밍 셀은 자료를 요청하지 않는다. 셀은 자기 몫을 가지고 오고 나머지
    // 결과는 주 Level 자료에 있다(9.6절).
    const auto cell = world_->GetLevelStreamingCell(level);
    const bool isCell = cell && cell.Value() != NoStreamingCell;
    if (isCell || !(instance.Value() == Guid{})) {
        TrackInstance(InstanceLevel{level, instance.Value(), isCell}, Move(part));
        return;
    }

    if (FindData(level) != nullptr) {
        return;
    }

    if (part) {
        if (AddPart(level, Move(part), false)) {
            Notify(level, LevelLightingChange::Registered);
            NotifyInstanceLevels(LevelLightingChange::Registered);
        }

        return;
    }

    if (LevelData* data = AddData(level); data != nullptr) {
        Start(*data);
    }
}

void LevelLightingRegistry::TrackInstance(const InstanceLevel& instance,
                                          SharedPtr<const LevelLightingPayload> part) noexcept {
    if (!instanceLevels_.TryPushBack(instance)) {
        const auto levelAsset = world_->GetLevelAsset(instance.level);
        Log::Warning(LogLevelLightingRegistry,
                     "Level {Level} (instance {Instance}) could not be tracked for lighting: "
                     "{Error}",
                     levelAsset ? levelAsset.Value().value : Guid{}, instance.guid,
                     ErrorCodeName(ErrorCode::OutOfMemory));
        return;
    }

    volumeRevision_ += instance.isCell ? 0 : 1;
    if (part) {
        (void)AddPart(instance.level, Move(part), instance.isCell);
    }

    // 자기 몫과 다른 Level의 자료를 한 번에 알린다.
    if (HasRegistered()) {
        Notify(instance.level, LevelLightingChange::Registered);
    }
}

bool LevelLightingRegistry::AddPart(ObjectHandle level,
                                    SharedPtr<const LevelLightingPayload> payload,
                                    bool isCell) noexcept {
    const auto levelAsset = world_->GetLevelAsset(level);
    const LightingPartPayload* part = LightingPartPayload::From(payload.Get());
    ErrorCode error = part != nullptr ? ErrorCode::None : ErrorCode::TypeMismatch;
    LevelData* data = nullptr;
    if (part != nullptr) {
        auto pushed = PushData(level);
        if (pushed) {
            data = pushed.Value();
        } else {
            error = pushed.Error();
        }
    }

#if ROCKS_WITH_EDITOR_DATA
    if (data != nullptr && !data->tables.lightAnswers.TryResize(part->Part().lights.Size())) {
        (void)dataByLevel_.Erase(level);
        (void)data_.TryPopBack();
        data = nullptr;
        error = ErrorCode::OutOfMemory;
    }
#endif

    if (data == nullptr) {
        Log::Warning(LogLevelLightingRegistry,
                     "Baked lighting carried by level {Level} could not be used: {Error}; it is "
                     "drawn unbuilt",
                     levelAsset ? levelAsset.Value().value : Guid{}, ErrorCodeName(error));
        ++stats_.failed;
        return false;
    }

    data->levelAsset = levelAsset ? levelAsset.Value() : AssetId{};
    data->isCell = isCell;
    data->payload = Move(payload);
    data->part = part;
    MarkRegistered(*data);
    return true;
}

Result<LevelLightingRegistry::LevelData*>
LevelLightingRegistry::PushData(ObjectHandle level) noexcept {
    auto made = UniquePtr<LevelData>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<LevelData*>::Failure(made.Error());
    }

    LevelData* data = made.Value().Get();
    data->level = level;
    if (auto pushed = data_.TryPushBack(Move(made.Value())); !pushed) {
        return Result<LevelData*>::Failure(pushed.Error());
    }

    if (auto indexed = dataByLevel_.InsertOrAssign(level, data); !indexed) {
        (void)data_.TryPopBack();
        return Result<LevelData*>::Failure(indexed.Error());
    }

    return Result<LevelData*>::Success(data);
}

LevelLightingRegistry::LevelData* LevelLightingRegistry::AddData(ObjectHandle level) noexcept {
    auto lighting = world_->GetLevelLightingData(level);
    if (!lighting || lighting.Value().IsNull()) {
        return nullptr;
    }

    auto levelAsset = world_->GetLevelAsset(level);
    auto pushed = PushData(level);
    if (!pushed) {
        Log::Warning(LogLevelLightingRegistry,
                     "Lighting data {Asset} of level {Level} could not be loaded: {Error}; the "
                     "level is drawn unbuilt",
                     lighting.Value().value, levelAsset ? levelAsset.Value().value : Guid{},
                     ErrorCodeName(pushed.Error()));
        ++stats_.failed;
        return nullptr;
    }

    LevelData* data = pushed.Value();
    data->asset = lighting.Value();
    data->levelAsset = levelAsset ? levelAsset.Value() : AssetId{};
    ++stats_.pending;
    return data;
}

void LevelLightingRegistry::Reload(ObjectHandle level) noexcept {
    if (closed_ || world_ == nullptr) {
        return;
    }

    if (LevelData* data = FindData(level); data != nullptr && data->part == nullptr) {
        const auto lighting = world_->GetLevelLightingData(level);
        if (lighting && lighting.Value() == data->asset) {
            // 같은 자료의 새 판은 판 번호가 알린다. 읽지 못한 자료는 파일이 이제 생겼을 수 있다.
            if (data->state == DataState::Failed && data->nextSerial == 0) {
                RequestNext(*data);
            }

            return;
        }
    }

    if (const usize index = FindDataIndex(level); index != LevelLightingNoIndex) {
        Release(index);
    }

    if (LevelData* data = AddData(level); data != nullptr) {
        Start(*data);
    }
}

void LevelLightingRegistry::Untrack(ObjectHandle level) noexcept {
    if (const usize instance = FindInstanceLevelIndex(level); instance != LevelLightingNoIndex) {
        if (HasRegistered()) {
            Notify(level, LevelLightingChange::Unregistering);
        }

        volumeRevision_ += instanceLevels_[instance].isCell ? 0 : 1;
        (void)instanceLevels_.TryRemoveAt(instance);
    }

    // 셀은 자기 몫도 놓는다(알림은 위에서 했다).
    if (const usize index = FindDataIndex(level); index != LevelLightingNoIndex) {
        Release(index);
    }
}

void LevelLightingRegistry::RaiseRevision(const LevelData& data) noexcept {
    if (data.isCell) {
        ++cellRevision_;
        volumeRevision_ += data.Volumes().IsEmpty() ? 0 : 1;
        return;
    }

    ++changeRevision_;
    ++volumeRevision_;
}

void LevelLightingRegistry::MarkRegistered(LevelData& data) noexcept {
    WarnDuplicateKeys(data);
    data.registration = nextRegistration_++;
    RaiseRevision(data);
    data.state = DataState::Registered;
#if ROCKS_WITH_EDITOR_DATA
    levelsChanged_ = true;
#endif
    ++stats_.registered;
    ++stats_.registrations;
}

void LevelLightingRegistry::Release(usize index) noexcept {
    LevelData& data = *data_[index];
    // 이 자료를 다른 Level도 쓸 수 있다. 셀의 몫은 그 셀만 쓰고 셀에는 이미 알렸다.
    const bool isShared = data.state == DataState::Registered && !data.isCell;
    if (data.state == DataState::Registered) {
        RaiseRevision(data);
    }

    if (isShared) {
        Notify(data.level, LevelLightingChange::Unregistering);
        NotifyInstanceLevels(LevelLightingChange::Unregistering);
    }

    if (data.state == DataState::Registered) {
        --stats_.registered;
    }

    LeaveWaiting(data);

    // 알림 안에서는 등록부가 바뀌지 않으므로 index가 그대로다. 티켓을 놓으면 다음 Pump의
    // Cancelled는 serial 확인에서 버려진다.
    (void)dataByLevel_.Erase(data.level);
    (void)data_.TryRemoveAt(index);
    // 남은 자료가 있으면 인스턴스 Level은 그 자료로 다시 찾아진다.
    if (isShared && HasRegistered()) {
        NotifyInstanceLevels(LevelLightingChange::Registered);
    }
}

void LevelLightingRegistry::WarnDuplicateKeys(const LevelData& data) noexcept {
    for (usize index = 0; index < data_.Size(); ++index) {
        const LevelData& other = *data_[index];
        if (&other == &data || other.state != DataState::Registered ||
            (data.isCell && other.level != world_->MainLevel())) {
            continue;
        }

        const LightBakeKey* duplicate = nullptr;
        for (const LightmapInstanceEntry& entry : data.Instances()) {
            if (FindLightmapInstance(other.Instances(), entry.key, entry.lod) != nullptr) {
                duplicate = &entry.key;
                break;
            }
        }

        for (usize light = 0; duplicate == nullptr && light < data.Lights().Size(); ++light) {
            if (FindBakedLight(other.Lights(), data.Lights()[light].key) != nullptr) {
                duplicate = &data.Lights()[light].key;
            }
        }

        if (duplicate != nullptr) {
            Log::Warning(LogLevelLightingRegistry,
                         "Light bake key {Key} of {Level} is already provided by {Other}; the "
                         "first registration wins",
                         LevelLightingKeyGuid(*duplicate), data.levelAsset.value,
                         other.levelAsset.value);
            ++stats_.duplicateWarnings;
            return;
        }
    }
}

void LevelLightingRegistry::NotifyInstanceLevels(LevelLightingChange change) noexcept {
    for (usize index = 0; index < instanceLevels_.Size(); ++index) {
        Notify(instanceLevels_[index].level, change);
    }
}

void LevelLightingRegistry::Notify(ObjectHandle level, LevelLightingChange change) noexcept {
    if (listeners_.IsEmpty() || world_ == nullptr) {
        return;
    }

    const bool outer = notifying_;
    notifying_ = true;
    for (usize index = 0; index < listeners_.Size(); ++index) {
        listeners_[index].listener(listeners_[index].owner, *world_, level, change);
    }

    notifying_ = outer;
}

bool LevelLightingRegistry::HasRegistered() const noexcept {
    return stats_.registered != 0;
}

LevelLightingRegistry::LevelData* LevelLightingRegistry::FindData(ObjectHandle level) noexcept {
    LevelData* const* found = dataByLevel_.Find(level);
    return found != nullptr ? *found : nullptr;
}

const LevelLightingRegistry::LevelData*
LevelLightingRegistry::FindData(ObjectHandle level) const noexcept {
    LevelData* const* found = dataByLevel_.Find(level);
    return found != nullptr ? *found : nullptr;
}

#if ROCKS_WITH_EDITOR_DATA
Guid LevelLightingRegistry::RegisteredPublishId(ObjectHandle level) const noexcept {
    const LevelData* data = FindData(level);
    return data != nullptr && data->state == DataState::Registered ? data->tables.publishId
                                                                   : Guid{};
}
#endif

usize LevelLightingRegistry::FindDataIndex(ObjectHandle level) const noexcept {
    for (usize index = 0; index < data_.Size(); ++index) {
        if (data_[index]->level == level) {
            return index;
        }
    }

    return LevelLightingNoIndex;
}

usize LevelLightingRegistry::FindInstanceLevelIndex(ObjectHandle level) const noexcept {
    for (usize index = 0; index < instanceLevels_.Size(); ++index) {
        if (instanceLevels_[index].level == level) {
            return index;
        }
    }

    return LevelLightingNoIndex;
}

} // namespace rocks
