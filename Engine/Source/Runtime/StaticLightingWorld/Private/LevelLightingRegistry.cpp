#include <AssetRuntime/OutermostPackage.h>
#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Engine/Engine.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <StaticLighting/LevelLightingData.generated.h>
#include <StaticLighting/LevelLightingData.h>
#include <StaticLighting/LevelLightingSearch.h>
#include <StaticLighting/Lightmap/LightmapDecode.h>
#include <StaticLightingWorld/ComponentLightBakeKey.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>
#include <StaticLightingWorld/LightingValidityProvider.h>
#include <StaticLightingWorld/LightingValidityTable.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponent.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include "LevelLightingCopy.h"
#include "LightingValiditySerial.h"

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::LevelLightingRegistry)

// 레벨 조명 자료 등록부다(Docs/Design/Ignis 14.6.8절).
namespace rocks {

namespace {

constexpr LogCategory LogLevelLightingRegistry{"StaticLightingWorld"};

// 찾지 못한 위치다.
constexpr usize LevelLightingNoIndex = NumericLimits<usize>::Max();

// 굽기 키의 Guid 꼴이다(Warning 인자·테이블 키 — high·low 그대로).
Guid LevelLightingKeyGuid(const LightBakeKey& key) noexcept {
    return Guid{key.high, key.low};
}

// object(atlas 참조 대상)의 패키지 AssetId다. null·실패면 빈 id다.
AssetId LevelLightingTextureId(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle object) noexcept {
    if (object.IsNull()) {
        return AssetId{};
    }

    auto id = OutermostPackageId(registry, access, object);
    return id ? id.Value() : AssetId{};
}

#if ROCKS_WITH_EDITOR_DATA
// keys에 sorted(LightBakeKeyLess 순)의 키가 하나라도 있는지다.
bool LevelLightingHasAnyKey(Span<const LightBakeKey> keys,
                            Span<const LightBakeKey> sorted) noexcept {
    for (const LightBakeKey& key : keys) {
        const usize at = algo::LowerBound(sorted, key, &LightBakeKeyLess);
        if (at < sorted.Size() && sorted[at] == key) {
            return true;
        }
    }

    return false;
}

// table의 인스턴스나 볼륨이 sorted의 광원을 하나라도 쓰는지다.
bool LevelLightingUsesAnyLight(const LightingValidityTable& table,
                               Span<const LightBakeKey> sorted) noexcept {
    for (const LightmapInstanceEntry& entry : table.Instances()) {
        if (LevelLightingHasAnyKey(entry.relevantStaticLights.View(), sorted)) {
            return true;
        }
    }

    for (const VolumeLightmapEntry& entry : table.Volumes()) {
        if (LevelLightingHasAnyKey(entry.data.includedStaticLights.View(), sorted)) {
            return true;
        }
    }

    return false;
}
#endif

} // namespace

LevelLightingRegistry::LevelLightingRegistry(Allocator& allocator) noexcept
    : allocator_(allocator), data_(allocator), dataByLevel_(allocator), instanceLevels_(allocator),
      embeddedInstances_(allocator), listeners_(allocator)
#if ROCKS_WITH_EDITOR_DATA
      ,
      lightComponents_(allocator)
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
#endif
    stats_.registered = 0;
    stats_.pending = 0;
    stats_.draining = 0;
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
    if (!key) {
        return LightmapInstanceFound{};
    }

    LightmapInstanceFound found = FindInstanceFor(component, key.Value(), lod);
#if ROCKS_WITH_EDITOR_DATA
    LightingValidityProvider* provider = GetLightingValidityProvider();
    if (provider == nullptr || !found.IsFound()) {
        return found;
    }

    const LevelData* data = FindData(found.level);
    const LightingValidityTable* table =
        data != nullptr ? FindUsableTable(*provider, *data) : nullptr;
    const LightmapInstanceEntry* judged =
        table != nullptr ? table->FindInstance(key.Value(), lod) : nullptr;
    if (judged == nullptr) {
        return found;
    }

    if (!provider->IsInstanceValid(*world_, component, *judged) ||
        !AreLightsValid(*provider, *table, judged->relevantStaticLights.View())) {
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
    LightingValidityProvider* provider = GetLightingValidityProvider();
    if (provider == nullptr || !found.IsFound()) {
        return found;
    }

    // 관련 광원 판정과 같은 답이어야 동적 직접광과 구운 직접광이 겹치지 않는다.
    LevelData* data = FindData(found.level);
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
    LightingValidityProvider* provider = GetLightingValidityProvider();
    if (provider == nullptr || !found.IsFound() || world_ == nullptr) {
        return found;
    }

    const LevelData* data = FindData(found.dataLevel);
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

Result<void> LevelLightingRegistry::UpdateValidity() noexcept {
#if ROCKS_WITH_EDITOR_DATA
    if (notifying_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (closed_ || world_ == nullptr) {
        return Result<void>::Success();
    }

    ++stats_.validityUpdates;
    LightingValidityProvider* provider = GetLightingValidityProvider();
    const uint64 serial = LightingValiditySerial();
    const uint64 revision = provider != nullptr ? provider->Revision() : 0;
    const bool reset = serial != validitySerial_ || revision != validityRevision_ ||
                       (provider != nullptr && levelsChanged_);
    validitySerial_ = serial;
    validityRevision_ = revision;
    levelsChanged_ = false;
    if (reset) {
        for (usize index = 0; index < data_.Size(); ++index) {
            LevelData& data = *data_[index];
            for (LightAnswer& answer : data.lightAnswers) {
                answer = LightAnswer::Unknown;
            }

            data.validityChanged = data.state == DataState::Registered;
        }
    } else if (provider != nullptr) {
        UpdateLightAnswers(*provider);
    }

    NotifyValidity();
#endif
    return Result<void>::Success();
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
    return state == DataState::Unbound || state == DataState::Draining ||
           state == DataState::Requested;
}

void LevelLightingRegistry::LeaveWaiting(const LevelData& data) noexcept {
    if (IsWaiting(data.state)) {
        --stats_.pending;
    }

    if (data.state == DataState::Draining) {
        --stats_.draining;
    }
}

LevelLightingRegistryStats LevelLightingRegistry::Stats() const noexcept {
    return stats_;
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
    if (data != nullptr && !data->lightAnswers.TryResize(part->Part().lights.Size())) {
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

    // 같은 에셋을 다시 구웠으면 atlas 텍스처도 같은 id의 새 판이다. 다른 에셋은 자기 텍스처를 쓴다.
    Array<AssetId> stale(allocator_);
    AssetId staleOwner;
    bool collected = true;
    if (const usize index = FindDataIndex(level); index != LevelLightingNoIndex) {
        staleOwner = data_[index]->asset;
        collected = CollectStaleTextures(*data_[index], stale);
        Release(index);
    }

    if (LevelData* data = AddData(level); data != nullptr) {
        if (!collected) {
            Drop(*data, ErrorCode::OutOfMemory);
            return;
        }

        if (data->asset == staleOwner) {
            data->staleTextures = Move(stale);
        }

        StartFresh(*data);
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

void LevelLightingRegistry::Start(LevelData& data) noexcept {
    if (manager_ == nullptr) {
        data.state = DataState::Unbound;
        return;
    }

    // 다시 구운 뒤 옛 판이 내려가기를 기다리는 곳이 있으면 상주한 것은 옛 판이다.
    const auto replacing = manager_->IsReplacementPending(data.asset);
    if (!replacing) {
        Drop(data, replacing.Error());
        return;
    }

    if (data.needsFresh || replacing.Value()) {
        StartFresh(data);
        return;
    }

    // 게임 편입은 로더가 미리 읽어 상주다(14.6.7절). 형은 Register가 본다.
    auto resident = manager_->AcquireResidentLease(data.asset);
    if (resident) {
        Register(data, Move(resident.Value()));
        return;
    }

    if (resident.Error() != ErrorCode::NotReady) {
        Drop(data, resident.Error());
        return;
    }

    Request(data);
}

void LevelLightingRegistry::StartFresh(LevelData& data) noexcept {
    if (manager_ == nullptr) {
        data.state = DataState::Unbound;
        data.needsFresh = true;
        return;
    }

    const auto held = FindHeldAsset(data);
    if (!held) {
        Drop(data, held.Error());
        return;
    }

    if (held.Value().IsNull()) {
        data.staleTextures.Clear();
        Request(data);
        return;
    }

    data.serial = nextSerial_++;
    auto callback = AssetReplaceableCallback::TryCreate(
        allocator_, [inbox = inbox_, level = data.level, serial = data.serial]() noexcept {
            if (inbox->owner != nullptr) {
                inbox->owner->OnReplaceable(level, serial);
            }
        });
    if (!callback) {
        Drop(data, callback.Error());
        return;
    }

    if (auto waiting = manager_->NotifyWhenReplaceable(held.Value(), Move(callback.Value()));
        !waiting) {
        Drop(data, waiting.Error());
        return;
    }

    data.state = DataState::Draining;
    ++stats_.draining;
}

void LevelLightingRegistry::OnReplaceable(ObjectHandle level, uint64 serial) noexcept {
    // 기다리는 동안 Level이 내려갔거나 또 바뀌었다.
    LevelData* data = FindData(level);
    if (data == nullptr || data->serial != serial || data->state != DataState::Draining) {
        ++stats_.staleNotices;
        return;
    }

    --stats_.draining;
    data->state = DataState::Unbound;
    // 남은 옛 텍스처가 있으면 이어서 기다린다.
    StartFresh(*data);
}

Result<AssetId> LevelLightingRegistry::FindHeldAsset(const LevelData& data) const noexcept {
    const auto replaceable = manager_->IsReplaceable(data.asset);
    if (!replaceable) {
        return Result<AssetId>::Failure(replaceable.Error());
    }

    if (!replaceable.Value()) {
        return Result<AssetId>::Success(data.asset);
    }

    for (const AssetId& texture : data.staleTextures) {
        const auto free = manager_->IsReplaceable(texture);
        if (!free) {
            return Result<AssetId>::Failure(free.Error());
        }

        if (!free.Value()) {
            return Result<AssetId>::Success(texture);
        }
    }

    return Result<AssetId>::Success(AssetId{});
}

bool LevelLightingRegistry::CollectStaleTextures(const LevelData& data,
                                                 Array<AssetId>& out) noexcept {
    // 앞선 다시 굽기를 아직 기다리는 중이면 그 목록도 이어받는다.
    if (!out.TryAppend(data.staleTextures.View())) {
        return false;
    }

    for (const LightingAtlasTextures& atlas : data.atlases) {
        const AssetId textures[] = {atlas.hqCoefficients, atlas.lqCoefficients, atlas.skyOcclusion,
                                    atlas.staticShadow};
        for (const AssetId& texture : textures) {
            if (!texture.IsNull() && !out.TryPushBack(texture)) {
                return false;
            }
        }
    }

    return true;
}

void LevelLightingRegistry::Request(LevelData& data) noexcept {
    AssetRequest request;
    request.id = data.asset;
    request.expectedType = GeneratedType<LevelLightingData>::Id();
    auto ticket = manager_->RequestAsset(request);
    if (!ticket) {
        Drop(data, ticket.Error());
        return;
    }

    data.serial = nextSerial_++;
    data.ticket = Move(ticket.Value());
    data.state = DataState::Requested;
    const ObjectHandle level = data.level;
    const uint64 serial = data.serial;
    auto callback = AssetReadyCallback::TryCreate(
        allocator_,
        [inbox = inbox_, level, serial](Result<AssetLease> lease, const AssetDiagnostic&) noexcept {
            // 등록부가 사라진 뒤(World 종료)면 받은 lease를 놓기만 한다.
            if (inbox->owner != nullptr) {
                inbox->owner->OnReady(level, serial, Move(lease));
            }
        });
    if (!callback) {
        data.ticket = LoadTicket();
        Drop(data, callback.Error());
        return;
    }

    // 등록이 실패하면 callback은 등록되지 않으므로 티켓을 놓아도 늦은 통지가 없다.
    if (auto registered = manager_->OnReady(data.ticket, TaskLane::Game, Move(callback.Value()));
        !registered) {
        data.ticket = LoadTicket();
        Drop(data, registered.Error());
    }
}

void LevelLightingRegistry::Register(LevelData& data, AssetLease lease) noexcept {
    ErrorCode error = ErrorCode::None;
    ObjectRegistry& registry = manager_->Registry();
    auto opened = manager_->With(lease, [&](ObjectHandle object) noexcept {
        const ObjectAccessContext& access = registry.OwnerAccess();
        auto resolved = registry.Resolve<LevelLightingData>(access, object);
        if (!resolved) {
            error = resolved.Error();
            return;
        }

        auto value = resolved.Value().Get();
        if (!value) {
            error = value.Error();
            return;
        }

        const LevelLightingData& source = *value.Value();
        if (auto valid = source.Validate(); !valid) {
            error = valid.Error();
            return;
        }

        for (const LightmapInstanceEntry& entry : source.instances) {
            auto slot = data.instances.TryEmplaceBack(allocator_);
            if (!slot || !CopyLightmapInstanceEntry(*slot.Value(), entry)) {
                error = ErrorCode::OutOfMemory;
                return;
            }

            NormalizeLightmapScaleAdd(*slot.Value());
        }

        if (!data.lights.TryAppend(source.lights.View())) {
            error = ErrorCode::OutOfMemory;
            return;
        }

#if ROCKS_WITH_EDITOR_DATA
        if (!data.lightAnswers.TryResize(data.lights.Size())) {
            error = ErrorCode::OutOfMemory;
            return;
        }

        data.publishId = source.publishId;
#endif

        for (const VolumeLightmapEntry& entry : source.volumes) {
            auto slot = data.volumes.TryEmplaceBack(allocator_);
            if (!slot || !CopyVolumeLightmapEntry(*slot.Value(), entry)) {
                error = ErrorCode::OutOfMemory;
                return;
            }
        }

        for (usize index = 0; index < source.atlases.Size(); ++index) {
            const LightmapAtlas& atlas = source.atlases[index];
            LightingAtlasTextures textures;
            textures.hqCoefficients =
                LevelLightingTextureId(registry, access, atlas.hqCoefficients.Handle());
            textures.lqCoefficients =
                LevelLightingTextureId(registry, access, atlas.lqCoefficients.Handle());
            textures.skyOcclusion =
                LevelLightingTextureId(registry, access, atlas.skyOcclusion.Handle());
            textures.staticShadow =
                LevelLightingTextureId(registry, access, atlas.staticShadow.Handle());
            if (!data.atlases.TryPushBack(textures)) {
                error = ErrorCode::OutOfMemory;
                return;
            }
        }
    });
    if (!opened) {
        error = opened.Error();
    }

    if (error != ErrorCode::None) {
        data.instances.Clear();
        data.lights.Clear();
        data.volumes.Clear();
        data.atlases.Clear();
#if ROCKS_WITH_EDITOR_DATA
        data.lightAnswers.Clear();
#endif
        Drop(data, error);
        return;
    }

    data.lease = Move(lease);
    --stats_.pending;
    MarkRegistered(data);
    // 올린 순서로 찾도록 배열 끝으로 옮긴다(뒤 자료를 한 칸씩 당겨 할당이 없다 — 주소는
    // UniquePtr라 그대로다).
    if (const usize index = FindDataIndex(data.level); index != LevelLightingNoIndex) {
        UniquePtr<LevelData> moved = Move(data_[index]);
        for (usize at = index; at + 1 < data_.Size(); ++at) {
            data_[at] = Move(data_[at + 1]);
        }

        data_[data_.Size() - 1] = Move(moved);
    }

    Notify(data.level, LevelLightingChange::Registered);
    NotifyInstanceLevels(LevelLightingChange::Registered);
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

void LevelLightingRegistry::OnReady(ObjectHandle level, uint64 serial,
                                    Result<AssetLease> lease) noexcept {
    LevelData* data = FindData(level);
    // 내린 뒤·다시 편입한 뒤의 callback(Cancelled·늦은 성공)은 버린다(받은 lease는 여기서 놓인다).
    if (data == nullptr || data->serial != serial || data->state != DataState::Requested) {
        ++stats_.staleNotices;
        return;
    }

    data->ticket = LoadTicket();
    if (!lease) {
        Drop(*data, lease.Error());
        return;
    }

    Register(*data, Move(lease.Value()));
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

void LevelLightingRegistry::Drop(LevelData& data, ErrorCode error) noexcept {
    Log::Warning(LogLevelLightingRegistry,
                 "Lighting data {Asset} of level {Level} could not be loaded: {Error}; the level "
                 "is drawn unbuilt",
                 data.asset.value, data.levelAsset.value, ErrorCodeName(error));
    LeaveWaiting(data);
    data.state = DataState::Failed;
#if ROCKS_WITH_EDITOR_DATA
    // 이 자료를 기다리느라 유효로 본 관련 광원이 있을 수 있다.
    levelsChanged_ = true;
#endif
    ++stats_.failed;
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

#if ROCKS_WITH_EDITOR_DATA

const LightingValidityTable*
LevelLightingRegistry::FindUsableTable(LightingValidityProvider& provider,
                                       const LevelData& data) const noexcept {
    const LightingValidityTable* table = provider.FindTable(data.asset);
    return table != nullptr && table->FingerprintVersion() == provider.FingerprintVersion()
               ? table
               : nullptr;
}

bool LevelLightingRegistry::RefreshLightComponents() noexcept {
    const uint64 revision = world_->LightRevision();
    if (lightComponentsBuilt_ && lightRevision_ == revision) {
        return true;
    }

    lightComponents_.Clear();
    lightComponentsBuilt_ = false;
    ++stats_.lightScans;
    bool failed = false;
    auto add = [&](ObjectHandle component) noexcept {
        if (failed || world_->IsPendingDestroy(component) ||
            !world_->Resolve<LightComponent>(component)) {
            return;
        }

        auto key = MakeLightBakeKey(*world_, allocator_, component);
        if (!key) {
            failed = key.Error() == ErrorCode::OutOfMemory;
            return;
        }

        failed = !lightComponents_.InsertOrAssign(LevelLightingKeyGuid(key.Value()), component);
    };
    world_->ForEachActor([&](ObjectHandle actor) noexcept {
        (void)world_->With<Actor>(actor, [&](Actor& value) noexcept {
            for (const ObjectHandle component : value.Components()) {
                add(component);
            }
        });
    });
    if (failed) {
        lightComponents_.Clear();
        return false;
    }

    lightRevision_ = revision;
    lightComponentsBuilt_ = true;
    return true;
}

bool LevelLightingRegistry::FindLightComponent(const LightBakeKey& key,
                                               ObjectHandle& out) noexcept {
    out = ObjectHandle{};
    if (!RefreshLightComponents()) {
        return false;
    }

    // 광원이 빠져도 LightRevision은 오르지 않는다. 장부에 없거나 파괴 대기면 없는 광원이다.
    const ObjectHandle* found = lightComponents_.Find(LevelLightingKeyGuid(key));
    if (found != nullptr && !world_->GetOwningActor(*found).IsNull() &&
        !world_->IsPendingDestroy(*found)) {
        out = *found;
    }

    return true;
}

LevelLightingRegistry::LightAnswer
LevelLightingRegistry::JudgeLight(LightingValidityProvider& provider, const LevelData& data,
                                  usize light) noexcept {
    const LightBakeKey& key = data.Lights()[light].key;
    ObjectHandle component;
    if (!FindLightComponent(key, component)) {
        return LightAnswer::Unknown;
    }

    const LightingValidityTable* table = FindUsableTable(provider, data);
    // 항목이 올라 있으면 그 Level은 열려 있다. 구울 때 있던 Level 인스턴스까지 다 있으면 지워진
    // 광원이고(11.3절), 아니면 빠진 인스턴스의 광원일 수 있다.
    if (component.IsNull()) {
        const bool isDeleted =
            table != nullptr && !CanLightBeUnloaded() && AreBakedInstancesPresent(*table);
        return isDeleted ? LightAnswer::Invalid : LightAnswer::Unknown;
    }

    const LightBakeLightEntry* judged = table != nullptr ? table->FindLight(key) : nullptr;
    if (judged == nullptr) {
        return LightAnswer::Unknown;
    }

    return provider.IsLightValid(*world_, component, *judged) ? LightAnswer::Valid
                                                              : LightAnswer::Invalid;
}

bool LevelLightingRegistry::IsLightEntryValid(LightingValidityProvider& provider, LevelData& data,
                                              usize light) noexcept {
    LightAnswer& answer = data.lightAnswers[light];
    if (answer == LightAnswer::Unknown) {
        answer = JudgeLight(provider, data, light);
    }

    return answer != LightAnswer::Invalid;
}

bool LevelLightingRegistry::AreLightsValid(LightingValidityProvider& provider,
                                           const LightingValidityTable& asking,
                                           Span<const LightBakeKey> lights) noexcept {
    for (const LightBakeKey& light : lights) {
        if (!IsRelevantLightValid(provider, asking, light)) {
            return false;
        }
    }

    return true;
}

bool LevelLightingRegistry::IsRelevantLightValid(LightingValidityProvider& provider,
                                                 const LightingValidityTable& asking,
                                                 const LightBakeKey& light) noexcept {
    // 줄의 순서는 14.9.10절 "관련 광원 판정" 표와 같다.
    if (const LightBakeLightFound found = FindLight(light); found.IsFound()) {
        LevelData& data = *FindData(found.level);
        return IsLightEntryValid(provider, data,
                                 static_cast<usize>(found.entry - data.Lights().Data()));
    }

    if (stats_.pending != 0) {
        return true;
    }

    ObjectHandle component;
    if (!FindLightComponent(light, component)) {
        return true;
    }

    return component.IsNull() && (CanLightBeUnloaded() || !AreBakedLevelsPresent(asking));
}

bool LevelLightingRegistry::CanLightBeUnloaded() const noexcept {
    // 편집 World는 셀로 나누지 않고 모두 편입한다.
    if (world_->Kind() == WorldKind::Editor) {
        return false;
    }

    const auto isStreaming = world_->With<WorldSettings>(
        world_->LevelWorldSettings(world_->MainLevel()),
        [](const WorldSettings& settings) noexcept { return settings.streaming.enabled; });
    return isStreaming && isStreaming.Value();
}

bool LevelLightingRegistry::AreBakedLevelsPresent(const LightingValidityTable& table) noexcept {
    for (const Guid& baked : table.BakedLevels()) {
        bool present = false;
        world_->ForEachLevel([&](ObjectHandle level) noexcept {
            const auto pending = world_->IsLevelPendingDestroy(level);
            const auto instance = world_->GetLevelInstanceGuid(level);
            const auto asset = world_->GetLevelAsset(level);
            // 셀은 주 Level의 일부라 Level로 세지 않는다.
            const auto cell = world_->GetLevelStreamingCell(level);
            const bool isWhole = pending && !pending.Value() && instance &&
                                 instance.Value() == Guid{} && cell &&
                                 cell.Value() == NoStreamingCell;
            present = present || (isWhole && asset && asset.Value().value == baked);
        });
        if (!present) {
            return false;
        }
    }

    return true;
}

bool LevelLightingRegistry::AreBakedInstancesPresent(
    const LightingValidityTable& table) const noexcept {
    for (const Guid& baked : table.BakedLevelInstances()) {
        bool present = false;
        for (const InstanceLevel& instance : instanceLevels_) {
            present = present || instance.guid == baked;
        }

        if (!present) {
            return false;
        }
    }

    return true;
}

void LevelLightingRegistry::UpdateLightAnswers(LightingValidityProvider& provider) noexcept {
    Array<LightBakeKey> flipped(allocator_);
    // 뒤집힌 키를 담지 못하면 모든 자료에 알린다.
    bool all = false;
    for (usize index = 0; index < data_.Size(); ++index) {
        LevelData& data = *data_[index];
        if (data.state != DataState::Registered) {
            continue;
        }

        for (usize light = 0; light < data.lightAnswers.Size(); ++light) {
            LightAnswer& answer = data.lightAnswers[light];
            // 모름은 아무도 묻지 않았거나 유효로 답한 것이다.
            if (answer == LightAnswer::Unknown) {
                continue;
            }

            // 이번에 판정할 수 없으면 앞선 답을 둔다.
            const LightAnswer judged = JudgeLight(provider, data, light);
            if (judged == LightAnswer::Unknown || judged == answer) {
                continue;
            }

            answer = judged;
            // 관련 광원으로 쓰는 곳이 없어도 광원 자신의 그리기가 바뀐다.
            data.validityChanged = true;
            if (!flipped.TryPushBack(data.Lights()[light].key)) {
                all = true;
            }
        }
    }

    if (!all && flipped.IsEmpty()) {
        return;
    }

    algo::Sort(flipped.View(), &LightBakeKeyLess);
    const Span<const LightBakeKey> sorted(flipped.Data(), flipped.Size());
    for (usize index = 0; index < data_.Size(); ++index) {
        LevelData& data = *data_[index];
        if (data.state != DataState::Registered) {
            continue;
        }

        const LightingValidityTable* table = FindUsableTable(provider, data);
        data.validityChanged = data.validityChanged || all ||
                               (table != nullptr && LevelLightingUsesAnyLight(*table, sorted));
    }
}

void LevelLightingRegistry::NotifyValidity() noexcept {
    bool notified = false;
    for (usize index = 0; index < data_.Size(); ++index) {
        LevelData& data = *data_[index];
        if (!data.validityChanged) {
            continue;
        }

        data.validityChanged = false;
        notified = true;
        ++changeRevision_;
        ++volumeRevision_;
        if (!data.isCell) {
            Notify(data.level, LevelLightingChange::ValidityChanged);
        }
    }

    // 인스턴스 Level의 결과는 주 Level 자료에 있다(9.6절). 셀은 자기 몫이 있어도 여기서 알린다.
    if (notified) {
        NotifyInstanceLevels(LevelLightingChange::ValidityChanged);
    }
}

#endif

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
    return data != nullptr && data->state == DataState::Registered ? data->publishId : Guid{};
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
