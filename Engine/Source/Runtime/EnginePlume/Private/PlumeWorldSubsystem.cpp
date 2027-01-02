#include <EnginePlume/PlumeWorldSubsystem.h>

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <EnginePlume/PlumeCollectionSubsystem.h>
#include <EnginePlume/PlumeSceneBridge.h>
#include <Plume/PlumeEmitterSimSettings.h>
#include <Plume/PlumePortCallContext.h>
#include <Plume/PlumePortDeferredCalls.h>
#include <Plume/PlumeSimulationHost.h>
#include <Plume/PlumeSimulationHostSettings.h>
#include <Plume/PlumeSystemSimSettings.h>
#include <World/SceneComponent.generated.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/SceneComponent.h>

#include "EnginePlumeLog.h"
#include "EnginePlumeVariables.h"
#include "PlumeDebugLineSource.h"
#include "PlumeOwnerVelocity.h"
#include "PlumeSkinningDataCache.h"
#include "PlumeUvMappingCache.h"

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::PlumeWorldSubsystem)

namespace rocks {

namespace {

// World 호스트 난수 seed다(PUD167 — 고정해 같은 World 진행을 다시 볼 수 있게 한다).
constexpr uint64 PlumeWorldHostSeed = 0;
// 마지막 Plume phase 번호다(PreRender).
constexpr uint32 PlumeLastPhase = PlumePhaseCount - 1;
// 프레임 처음 항목(phase 0)의 priority다. 효과 컴포넌트 solo 보조 tick(priority −1)보다 먼저 돌아
// 보조 tick이 늘 열린 프레임에서 돈다(PUD188 — solo 전환은 프레임 끝으로 미뤄지고 solo 인스턴스도
// BeginFrame이 올린 호스트 시간을 본다). 다른 phase 항목은 0이라 보조 tick 뒤에 돈다.
constexpr int32 PlumeFrameStartPriority = -2;
// 인스턴스 소유자 종류 key다(9.17.2절 — 주소만 쓴다). 내용이 이 모듈·타입에만 있는 문자열이라
// 링커가 같은 값의 읽기 전용 데이터를 합쳐(/OPT:ICF 등) 다른 소유자 종류와 주소가 같아질 수 없다.
constexpr char PlumeWorldOwnerKind[] = "rocks::PlumeWorldSubsystem";
// 소유자 tag의 효과 번호 자리다(위 32 bit 번호, 아래 32 bit 세대).
constexpr uint32 PlumeOwnerTagIndexShift = 32;
constexpr uint64 PlumeOwnerTagGenerationMask = NumericLimits<uint32>::Max();

constexpr uint64 PlumeOwnerTag(uint32 index, uint32 generation) noexcept {
    return (static_cast<uint64>(index) << PlumeOwnerTagIndexShift) | generation;
}

#if ROCKS_WITH_EDITOR_DATA
bool IsFiniteEditorView(const PlumeEditorView& view) noexcept {
    return math::IsFinite(view.location.x) && math::IsFinite(view.location.y) &&
           math::IsFinite(view.location.z) && math::IsFinite(view.rotation.pitch) &&
           math::IsFinite(view.rotation.yaw) && math::IsFinite(view.rotation.roll) &&
           math::IsFinite(view.fov) && math::IsFinite(view.viewportSize.x) &&
           math::IsFinite(view.viewportSize.y);
}
#endif

// Plume World subsystem을 만들지다(PUD166·PUD454): Game·Editor·Tryout·Preview World이고 전용 서버
// World가 아닐 때 참이다. 서버는 화면을 그리지 않으므로 효과를 돌리지 않는다(UE NC 1324–1333 —
// 모듈은 두고 활성만 건너뜀). subsystem이 없으면 효과 컴포넌트는 활성 요청을 조용히 끝낸다.
bool PlumeWorldSubsystemWanted(const void* owner) noexcept {
    return WorldSubsystemWithPreview(owner) &&
           !static_cast<const World*>(owner)->IsDedicatedServer();
}

} // namespace

PlumeWorldSubsystem::PlumeWorldSubsystem(Allocator& allocator) noexcept
    : allocator_(allocator), effects_(allocator), freeEffects_(allocator), batches_(allocator),
      estimates_(allocator), notices_(allocator) {
}

PlumeWorldSubsystem::~PlumeWorldSubsystem() = default;

WorldSubsystemType PlumeWorldSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<PlumeWorldSubsystem>();
    type.name = "Plume";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<PlumeWorldSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    type.shouldCreate = &PlumeWorldSubsystemWanted;
    // 컬렉션 값은 선택 의존이다(만들기·정리 차례만 — 12.12.4절, PUD555).
    static const SubsystemKey optional[] = {SubsystemKeyOf<PlumeCollectionSubsystem>()};
    type.optionalDependencies = Span<const SubsystemKey>(optional);
    return type;
}

Result<void> PlumeWorldSubsystem::Initialize(World& world) noexcept {
    world_ = &world;
    auto debugLines = UniquePtr<PlumeDebugLineSource>::TryMake(allocator_, allocator_);
    if (!debugLines) {
        return Result<void>::Failure(debugLines.Error());
    }

    debugLines_ = Move(debugLines.Value());
    auto uvMappings = UniquePtr<PlumeUvMappingCache>::TryMake(allocator_, allocator_);
    if (!uvMappings) {
        return Result<void>::Failure(uvMappings.Error());
    }

    uvMappings_ = Move(uvMappings.Value());
    auto skinningData = UniquePtr<PlumeSkinningDataCache>::TryMake(allocator_, allocator_);
    if (!skinningData) {
        return Result<void>::Failure(skinningData.Error());
    }

    skinningData_ = Move(skinningData.Value());
    PlumeSimulationHostSettings settings;
    settings.seed = PlumeWorldHostSeed;
    auto host = UniquePtr<PlumeSimulationHost>::TryMake(allocator_, settings);
    if (!host) {
        return Result<void>::Failure(host.Error());
    }

    host_ = Move(host.Value());
    return Result<void>::Success();
}

void PlumeWorldSubsystem::PostInitialize(World& world) noexcept {
    for (uint32 phase = 0; phase < PlumePhaseCount; ++phase) {
        TickFunctionSettings settings;
        settings.phase = PlumePhaseTickPhase(phase);
        settings.priority = phase == 0 ? PlumeFrameStartPriority : 0;
        if (auto registered =
                world.RegisterSubsystemTickFunction(*this, static_cast<uint8>(phase), settings);
            !registered) {
            Log::Error(LogEnginePlume,
                       "Plume phase {Phase} tick function was not registered ({Error})", phase,
                       ErrorCodeName(registered.Error()));
        }
    }
}

void PlumeWorldSubsystem::OnWorldEndPlay(World& world) noexcept {
    Cleanup(world);
}

void PlumeWorldSubsystem::Deinitialize(World& world) noexcept {
    Cleanup(world);
    world_ = nullptr;
}

void PlumeWorldSubsystem::Cleanup(World& world) noexcept {
    if (cleanedUp_) {
        return;
    }

    cleanedUp_ = true;
    for (uint32 phase = 0; phase < PlumePhaseCount; ++phase) {
        if (world.IsSubsystemTickFunctionRegistered(*this, static_cast<uint8>(phase))) {
            (void)world.UnregisterSubsystemTickFunction(*this, static_cast<uint8>(phase));
        }
    }

    // 효과 기록을 먼저 무효로 만든다(인스턴스는 묶음과 함께 없어진다).
    for (EffectRecord& record : effects_) {
        if (record.live) {
            record.live = false;
            ++record.generation;
            record.instance = nullptr;
            record.home = nullptr;
            record.data = SharedPtr<const PlumeSystemRuntimeData>();
        }
    }

    liveEffects_ = 0;
    notices_.Clear();
    if (host_) {
        for (BatchEntry& entry : batches_) {
            if (auto removed = host_->RemoveSystem(entry.batch); !removed) {
                Log::Error(LogEnginePlume,
                           "Plume batch of {System} was not removed at cleanup ({Error})",
                           entry.data->name.View(), ErrorCodeName(removed.Error()));
            }
        }
    }

    // 전달 중이면 보관함이 호출 동안 살아 있도록 호스트 해제를 전달 끝으로 미룬다(9.15.5절).
    if (!delivering_) {
        ReleaseHost();
    }

    // 디버그 선 공급자를 뗀다(09.19-Pu8g2DebugDrawPort.ko.md 9.19.8절). 편집 World의
    // Deinitialize에서 LineBatch가 먼저 정리됐으면 GetSubsystem이 null이고 공급자 목록도 함께
    // 없어졌다.
    if (debugLines_) {
        debugLines_->Detach(world.GetSubsystem<LineBatchSubsystem>());
    }

    // 캐시가 쥔 매핑(과 그 lease)을 놓는다(9.20.9절). 인스턴스가 쥔 매핑은 인스턴스와 함께 간다.
    if (uvMappings_) {
        uvMappings_->Clear();
    }

    // 공유 skinning 약한 목록을 비운다(9.21.5절 수명 — 항목은 인스턴스와 함께 간다).
    if (skinningData_) {
        skinningData_->Clear();
    }
}

PlumeDebugLineSource* PlumeWorldSubsystem::DebugLines() const noexcept {
    return debugLines_.Get();
}

PlumeUvMappingCache* PlumeWorldSubsystem::UvMappings() const noexcept {
    return uvMappings_.Get();
}

PlumeSkinningDataCache* PlumeWorldSubsystem::SkinningData() const noexcept {
    return skinningData_.Get();
}

void PlumeWorldSubsystem::ReleaseHost(usize taken) noexcept {
    // 끝나는 World의 handler에는 값을 보내지 않는다(PUD308 — UE flush는 부른다).
    const usize dropped = taken + (host_ ? host_->DeferredCalls().Discard() : 0);
    if (dropped != 0) {
        Log::Info(LogEnginePlume, "Plume dropped {Count} deferred port calls at world cleanup",
                  dropped);
    }

    // 호스트를 먼저 없앤다: 남은 묶음의 이미터가 추정 기록에 Forget하고 공유 값의 compiled를 쓴다.
    host_.Reset();
    batches_.Clear();
    estimates_.Clear();
}

Result<void> PlumeWorldSubsystem::DeliverDeferredCalls() noexcept {
    if (inGroupTick_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (delivering_ || cleanedUp_ || !host_ || world_ == nullptr) {
        return Result<void>::Success();
    }

    PlumePortDeferredCalls& calls = host_->DeferredCalls();
    const PlumePortCallContext context{&world_->Objects(), &calls};
    delivering_ = true;
    usize dropped = 0;
    // 부르는 동안 들어온 호출(handler가 부른 AddEffect warmup·AdvanceEffect)은 다시 꺼내 이어
    // 부른다.
    while (!cleanedUp_ && calls.Count() != 0) {
        Array<PlumePortDeferredCall> taken = calls.Take();
        for (usize index = 0; index < taken.Size(); ++index) {
            if (cleanedUp_) {
                dropped += taken.Size() - index;
                break;
            }

            taken[index].call(context);
        }
    }

    delivering_ = false;
    if (cleanedUp_) {
        ReleaseHost(dropped);
    }

    return Result<void>::Success();
}

PlumeWorldSubsystem::EffectRecord* PlumeWorldSubsystem::Find(PlumeEffectHandle effect) noexcept {
    if (effect.IsNull() || effect.index >= effects_.Size()) {
        return nullptr;
    }

    EffectRecord& record = effects_[effect.index];
    return record.live && record.generation == effect.generation ? &record : nullptr;
}

const PlumeWorldSubsystem::EffectRecord*
PlumeWorldSubsystem::Find(PlumeEffectHandle effect) const noexcept {
    if (effect.IsNull() || effect.index >= effects_.Size()) {
        return nullptr;
    }

    const EffectRecord& record = effects_[effect.index];
    return record.live && record.generation == effect.generation ? &record : nullptr;
}

uint32 PlumeWorldSubsystem::Placement(uint32 phase) const noexcept {
    if (phaseCursor_ < 0 || phase > static_cast<uint32>(phaseCursor_)) {
        return phase;
    }

    // 이미 돌았거나 도는 phase다: 아직 돌지 않은 다음 phase, 없으면 PrePhysics(다음 프레임).
    const uint32 next = static_cast<uint32>(phaseCursor_) + 1;
    return next < PlumePhaseCount ? next : 0;
}

PlumeWorldSubsystem::BatchEntry*
PlumeWorldSubsystem::FindEntry(const PlumeSystemBatch* batch) noexcept {
    for (BatchEntry& entry : batches_) {
        if (entry.batch == batch) {
            return &entry;
        }
    }

    return nullptr;
}

const ParticleAllocationEstimate*
PlumeWorldSubsystem::FindEstimate(const PlumeSystemRuntimeData& data,
                                  usize emitter) const noexcept {
    for (const UniquePtr<EstimateRecord>& record : estimates_) {
        if (record->key == &data) {
            return emitter < record->estimates.Size() ? record->estimates[emitter].Get() : nullptr;
        }
    }

    return nullptr;
}

Result<PlumeWorldSubsystem::EstimateRecord*>
PlumeWorldSubsystem::FindOrAddEstimates(const PlumeSystemRuntimeData& data) noexcept {
    for (UniquePtr<EstimateRecord>& record : estimates_) {
        if (record->key == &data) {
            return Result<EstimateRecord*>::Success(record.Get());
        }
    }

    auto made = UniquePtr<EstimateRecord>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<EstimateRecord*>::Failure(made.Error());
    }

    made.Value()->key = &data;
    if (auto reserved = made.Value()->estimates.TryReserve(data.emitters.Size()); !reserved) {
        return Result<EstimateRecord*>::Failure(reserved.Error());
    }

    for (usize index = 0; index < data.emitters.Size(); ++index) {
        auto estimate = UniquePtr<ParticleAllocationEstimate>::TryMake(allocator_);
        if (!estimate) {
            return Result<EstimateRecord*>::Failure(estimate.Error());
        }

        (void)made.Value()->estimates.TryPushBack(Move(estimate.Value()));
    }

    EstimateRecord* record = made.Value().Get();
    if (auto pushed = estimates_.TryPushBack(Move(made.Value())); !pushed) {
        return Result<EstimateRecord*>::Failure(pushed.Error());
    }

    return Result<EstimateRecord*>::Success(record);
}

Result<PlumeWorldSubsystem::BatchEntry*>
PlumeWorldSubsystem::FindOrAddEntry(const SharedPtr<const PlumeSystemRuntimeData>& data,
                                    uint32 phase) noexcept {
    for (BatchEntry& entry : batches_) {
        if (entry.data.Get() == data.Get() && entry.phase == phase) {
            return Result<BatchEntry*>::Success(&entry);
        }
    }

    if (auto reserved = batches_.TryEnsureCapacity(batches_.Size() + 1); !reserved) {
        return Result<BatchEntry*>::Failure(reserved.Error());
    }

    auto estimates = FindOrAddEstimates(*data);
    if (!estimates) {
        return Result<BatchEntry*>::Failure(estimates.Error());
    }

    // 설정 틀을 복사해 무리 번호와 이미터 estimate만 바꾼다(8.22.4절).
    Array<PlumeEmitterSimSettings> emitters(allocator_);
    if (auto copied = emitters.TryAppend(data->emitters.View()); !copied) {
        return Result<BatchEntry*>::Failure(copied.Error());
    }

    for (usize index = 0; index < emitters.Size(); ++index) {
        emitters[index].estimate = estimates.Value()->estimates[index].Get();
    }

    PlumeSystemSimSettings settings = data->settings;
    settings.tickGroup = phase;
    settings.emitters = emitters.View();
    auto batch = host_->AddSystem(settings);
    if (!batch) {
        // 방금 만든 기록(묶음 0)이면 지운다.
        if (estimates.Value()->batches == 0) {
            for (usize record = 0; record < estimates_.Size(); ++record) {
                if (estimates_[record].Get() == estimates.Value()) {
                    (void)estimates_.TryRemoveAtSwap(record);
                    break;
                }
            }
        }

        return Result<BatchEntry*>::Failure(batch.Error());
    }

    ++estimates.Value()->batches;
    BatchEntry entry;
    entry.data = data;
    entry.phase = phase;
    entry.batch = batch.Value();
    entry.estimates = estimates.Value();
    (void)batches_.TryPushBack(Move(entry));
    return Result<BatchEntry*>::Success(&batches_.Last());
}

Result<PlumeEffectHandle>
PlumeWorldSubsystem::AddEffect(SharedPtr<const PlumeSystemRuntimeData> data, uint32 phase,
                               const PlumeEffectOwner& owner,
                               const PlumeInstanceSimSettings& instanceSettings) noexcept {
    if (cleanedUp_ || !host_) {
        return Result<PlumeEffectHandle>::Failure(ErrorCode::ShuttingDown);
    }

    if (inGroupTick_) {
        return Result<PlumeEffectHandle>::Failure(ErrorCode::WrongContext);
    }

    if (!data || phase >= PlumePhaseCount) {
        return Result<PlumeEffectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    // 소유자는 subsystem만 정한다(9.17.2절).
    if (instanceSettings.owner != nullptr || instanceSettings.ownerTag != 0) {
        return Result<PlumeEffectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    // 기록 자리를 먼저 마련한다(번호를 고른 뒤 실패하지 않게).
    if (freeEffects_.IsEmpty()) {
        if (auto reserved = effects_.TryEnsureCapacity(effects_.Size() + 1); !reserved) {
            return Result<PlumeEffectHandle>::Failure(reserved.Error());
        }
    }

    const uint32 placed = Placement(phase);
    auto entry = FindOrAddEntry(data, placed);
    if (!entry) {
        return Result<PlumeEffectHandle>::Failure(entry.Error());
    }

    // 번호·세대와 기록의 owner를 AddInstance 앞에 정한다: 첫 warmup이 AddInstance 안에서 돌고 그때
    // 포트 tick이 OwnerComponent로 소유 컴포넌트를 찾는다(9.17.2절 차례).
    uint32 index = 0;
    const bool reused = !freeEffects_.IsEmpty();
    if (reused) {
        index = freeEffects_.Last();
        (void)freeEffects_.TryPopBack();
    } else {
        index = static_cast<uint32>(effects_.Size());
        (void)effects_.TryPushBack(EffectRecord{});
    }

    effects_[index].adding = true;
    effects_[index].owner = owner;
    PlumeInstanceSimSettings settings = instanceSettings;
    // 컬렉션 값이 주어지지 않았으면 소유자 override → 시스템 override → World 값으로 고른다
    // (12.12.5절).
    Array<SharedPtr<PlumeCollectionStore>> collectionStores(allocator_);
    if (settings.collections.IsEmpty() && !data->compiled.collections.IsEmpty()) {
        auto resolved = ResolveOwnerCollections(*data, owner, collectionStores);
        if (!resolved) {
            ReleaseEffectSlot(index, reused);
            RemoveEmptyEntriesIfIdle();
            return Result<PlumeEffectHandle>::Failure(resolved.Error());
        }

        settings.collections = collectionStores.View();
    }

    settings.owner = this;
    settings.ownerTag = PlumeOwnerTag(index, effects_[index].generation);
    PlumeSystemBatch* batch = entry.Value()->batch;
    auto instance = batch->AddInstance(settings);
    if (!instance) {
        ReleaseEffectSlot(index, reused);
        RemoveEmptyEntriesIfIdle();
        return Result<PlumeEffectHandle>::Failure(instance.Error());
    }

    ++entry.Value()->effects;
    EffectRecord& record = effects_[index];
    record.adding = false;
    record.live = true;
    record.instance = instance.Value();
    record.home = batch;
    record.data = Move(data);
    record.phase = phase;
    record.placed = placed;
    // 더하기가 첫 활성이다.
    record.activation = 1;
    record.transformWarned = false;
    record.velocityWarned = false;
    record.solo = false;
    record.soloWarned = false;
    ++liveEffects_;
    const PlumeEffectHandle effect{index, record.generation};
    record.instance->SetCompletionHandler(PlumeCompletionHandler::CreateLambda(
        [this, effect](PlumeSystemInstance&, bool) noexcept { OnInstanceComplete(effect); }));
    // 더하는 동안 끝났으면(돌 이미터 없음·warmup 중 완료) 처리기가 없어 놓친 알림을 보낸다.
    if (record.instance->IsComplete()) {
        OnInstanceComplete(effect);
    }

    // warmup이 뒤 tick에서 넣은 호출을 보낸다(완료 알림 뒤 — 9.15.5절).
    (void)DeliverDeferredCalls();
    return Result<PlumeEffectHandle>::Success(effect);
}

void PlumeWorldSubsystem::ReleaseEffectSlot(uint32 index, bool reused) noexcept {
    // handle을 내준 적이 없으므로 세대는 올리지 않고 번호를 돌린다.
    effects_[index].adding = false;
    effects_[index].owner = PlumeEffectOwner{};
    if (reused) {
        // 방금 꺼낸 자리라 용량이 남아 있다(할당하지 않는다).
        (void)freeEffects_.TryPushBack(index);
    } else {
        (void)effects_.TryPopBack();
    }
}

Result<void>
PlumeWorldSubsystem::ResolveCollections(const PlumeSystemRuntimeData& data,
                                        Span<const ObjectHandle> overrides,
                                        Array<SharedPtr<PlumeCollectionStore>>& out) noexcept {
    PlumeCollectionSubsystem* collections = world_->GetSubsystem<PlumeCollectionSubsystem>();
    if (collections == nullptr) {
        Log::Error(LogEnginePlume,
                   "Plume system {System} reads parameter collections but the World has no "
                   "PlumeCollections subsystem",
                   data.name.View());
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 값 만들기 실패는 ResolveStores가 Error 로그를 낸다.
    return collections->ResolveStores(data, overrides, out);
}

Result<void>
PlumeWorldSubsystem::ResolveOwnerCollections(const PlumeSystemRuntimeData& data,
                                             const PlumeEffectOwner& owner,
                                             Array<SharedPtr<PlumeCollectionStore>>& out) noexcept {
    Array<ObjectHandle> overrides(allocator_);
    if (owner.collectionsOf != nullptr && !owner.component.IsNull()) {
        if (auto listed = owner.collectionsOf(*world_, owner.component, overrides); !listed) {
            return listed;
        }
    }

    return ResolveCollections(data, overrides.View(), out);
}

Result<void> PlumeWorldSubsystem::ApplyEffectCollections(EffectRecord& record) noexcept {
    record.collectionsPending = false;
    if (record.instance == nullptr || record.data->compiled.collections.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<SharedPtr<PlumeCollectionStore>> stores(allocator_);
    ErrorCode error = ErrorCode::None;
    if (auto resolved = ResolveOwnerCollections(*record.data, record.owner, stores); !resolved) {
        error = resolved.Error();
    } else if (auto set = record.instance->SetCollections(stores.View()); !set) {
        error = set.Error();
    }

    if (error == ErrorCode::None) {
        return Result<void>::Success();
    }

    Log::Error(LogEnginePlume,
               "Plume system {System} effect could not rebind its parameter collections "
               "({Error}); the effect completes",
               record.data->name.View(), ErrorCodeName(error));
    record.instance->Deactivate(true);
    return Result<void>::Failure(error);
}

Result<void> PlumeWorldSubsystem::RebindEffectCollections(PlumeEffectHandle effect) noexcept {
    if (inGroupTick_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    EffectRecord* record = Find(effect);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    // 알림 중이면 다음 경계에서 한다(SetEffectSolo와 같은 규칙 — 12.12.8절).
    if (host_->IsBusy()) {
        record->collectionsPending = true;
        return Result<void>::Success();
    }

    ++deferNotices_;
    auto applied = ApplyEffectCollections(*record);
    --deferNotices_;
    DispatchNotices();
    return applied;
}

Result<void> PlumeWorldSubsystem::RemoveEffect(PlumeEffectHandle effect) noexcept {
    if (inGroupTick_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    EffectRecord* record = Find(effect);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    PlumeSystemInstance* instance = record->instance;
    PlumeSystemBatch* current = instance->Batch();
    if (auto removed = current->RemoveInstance(instance); !removed) {
        Log::Error(LogEnginePlume, "Plume effect instance of {System} was not removed ({Error})",
                   record->data->name.View(), ErrorCodeName(removed.Error()));
    }

    if (BatchEntry* entry = FindEntry(record->home)) {
        --entry->effects;
    }

    record->live = false;
    ++record->generation;
    record->instance = nullptr;
    record->home = nullptr;
    record->data = SharedPtr<const PlumeSystemRuntimeData>();
    record->owner = PlumeEffectOwner{};
    --liveEffects_;
    if (auto pushed = freeEffects_.TryPushBack(effect.index); !pushed) {
        // 자리를 다시 쓰지 못할 뿐이다(handle 세대는 이미 올랐다).
        Log::Warning(LogEnginePlume, "Plume effect slot {Index} is not reused ({Error})",
                     effect.index, ErrorCodeName(pushed.Error()));
    }

    RemoveEmptyEntriesIfIdle();
    return Result<void>::Success();
}

const void* PlumeWorldSubsystem::Kind() const noexcept {
    return PlumeWorldOwnerKind;
}

const PlumeWorldSubsystem*
PlumeWorldSubsystem::FromInstance(const PlumeSystemInstance& instance) noexcept {
    const IPlumeInstanceOwner* owner = instance.Owner();
    if (owner == nullptr || owner->Kind() != PlumeWorldOwnerKind) {
        return nullptr;
    }

    return static_cast<const PlumeWorldSubsystem*>(owner);
}

ObjectHandle
PlumeWorldSubsystem::OwnerComponent(const PlumeSystemInstance& instance) const noexcept {
    if (instance.Owner() != this) {
        return ObjectHandle();
    }

    const uint64 tag = instance.OwnerTag();
    const uint32 index = static_cast<uint32>(tag >> PlumeOwnerTagIndexShift);
    const uint32 generation = static_cast<uint32>(tag & PlumeOwnerTagGenerationMask);
    if (index >= effects_.Size()) {
        return ObjectHandle();
    }

    const EffectRecord& record = effects_[index];
    if (!(record.live || record.adding) || record.generation != generation) {
        return ObjectHandle();
    }

    return record.owner.component;
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> PlumeWorldSubsystem::SetEditorView(const PlumeEditorView& view) noexcept {
    if (!IsFiniteEditorView(view)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    editorView_ = view;
    hasEditorView_ = true;
    return Result<void>::Success();
}

void PlumeWorldSubsystem::ClearEditorView() noexcept {
    hasEditorView_ = false;
}

const PlumeEditorView* PlumeWorldSubsystem::EditorView() const noexcept {
    return hasEditorView_ ? &editorView_ : nullptr;
}
#endif

PlumeSystemInstance* PlumeWorldSubsystem::FindInstance(PlumeEffectHandle effect) const noexcept {
    const EffectRecord* record = Find(effect);
    return record != nullptr ? record->instance : nullptr;
}

Result<void> PlumeWorldSubsystem::MoveEffect(PlumeEffectHandle effect, uint32 phase) noexcept {
    EffectRecord* record = Find(effect);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (record->instance->Batch() != record->home) {
        // solo(또는 warmup 중)다 — 옮기지 않는다.
        return Result<void>::Success();
    }

    const SharedPtr<const PlumeSystemRuntimeData> data = record->data;
    auto entry = FindOrAddEntry(data, phase);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    PlumeSystemBatch* source = record->home;
    PlumeSystemBatch* target = entry.Value()->batch;
    // 꺼진 묶음으로 옮기면 완료 알림이 곧바로 온다 — 모았다가 부르는 쪽이 보낸다(받는 함수가 표를
    // 바꾸기 전에 기록을 마저 고친다).
    ++deferNotices_;
    auto moved = host_->MoveInstance(*record->instance, *target);
    --deferNotices_;
    if (!moved) {
        return moved;
    }

    if (BatchEntry* old = FindEntry(source)) {
        --old->effects;
    }

    if (BatchEntry* added = FindEntry(target)) {
        ++added->effects;
    }

    record->home = target;
    record->placed = phase;
    return Result<void>::Success();
}

Result<void> PlumeWorldSubsystem::SetEffectPhase(PlumeEffectHandle effect, uint32 phase) noexcept {
    if (inGroupTick_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    EffectRecord* record = Find(effect);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (phase >= PlumePhaseCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    record->phase = phase;
    // 늦어지고 놓인 phase가 아직 돌지 않았을 때만 바로 옮긴다(PUD168).
    const bool notRunYet = phaseCursor_ < 0 || record->placed > static_cast<uint32>(phaseCursor_);
    if (phase <= record->placed || !notRunYet) {
        return Result<void>::Success();
    }

    auto moved = MoveEffect(effect, phase);
    DispatchNotices();
    if (!moved && moved.Error() == ErrorCode::WrongContext) {
        // 호스트 알림 중이다 — 다음 경계에서 옮긴다.
        return Result<void>::Success();
    }

    return moved;
}

Result<void> PlumeWorldSubsystem::SetEffectSolo(PlumeEffectHandle effect, bool solo) noexcept {
    if (inGroupTick_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    EffectRecord* record = Find(effect);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    // 열린 프레임은 프레임 끝, 알림 중은 다음 경계에서 옮긴다(PUD188 — 한 프레임에 묶음과 보조
    // tick이 같은 인스턴스를 두 번 돌리거나 한 번도 돌리지 않게).
    if (host_->IsFrameOpen() || host_->IsBusy() || record->instance->IsForcedSolo() == solo) {
        record->solo = solo;
        return Result<void>::Success();
    }

    // home으로 돌아오는 인스턴스가 꺼진 묶음이면 완료 알림이 곧바로 온다 — 모았다가 보낸다.
    ++deferNotices_;
    auto set = host_->SetSolo(*record->instance, solo);
    --deferNotices_;
    if (!set) {
        DispatchNotices();
        return set;
    }

    record = Find(effect);
    record->solo = solo;
    if (!solo) {
        RefreshPhase(effect);
        record = Find(effect);
    }

    if (!solo && record->phase != record->placed) {
        const uint32 phase = record->phase;
        ++deferNotices_;
        auto moved = MoveEffect(effect, phase);
        --deferNotices_;
        if (!moved) {
            Log::Warning(LogEnginePlume,
                         "Plume effect of {System} was not moved to phase {Phase} ({Error})",
                         Find(effect)->data->name.View(), phase, ErrorCodeName(moved.Error()));
        }
    }

    DispatchNotices();
    return Result<void>::Success();
}

bool PlumeWorldSubsystem::IsEffectSolo(PlumeEffectHandle effect) const noexcept {
    const EffectRecord* record = Find(effect);
    return record != nullptr && record->solo;
}

Result<void> PlumeWorldSubsystem::TickSoloEffect(PlumeEffectHandle effect, PlumeAgeDriver& driver,
                                                 float deltaTime) noexcept {
    if (inGroupTick_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    EffectRecord* record = Find(effect);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    // 완료 함수가 효과 표를 바꿀 수 있으므로 기록을 다시 보지 않는다. 포트 앞 tick은 이 효과의
    // phase를 지금 phase로 본다(9.21.5절 tick 3 — 공유 skinning 부탁).
    soloPhase_ = static_cast<int32>(record->phase);
    const ObjectHandle component = record->owner.component;
    auto ticked = PlumeTickAgeDriver(*host_, *record->instance, driver, deltaTime);
    soloPhase_ = -1;
    (void)DeliverDeferredCalls();
    NotifyEffectTicked(component);
    return ticked;
}

Result<void> PlumeWorldSubsystem::AdvanceEffect(PlumeEffectHandle effect, int32 ticks,
                                                float deltaTime) noexcept {
    if (inGroupTick_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    EffectRecord* record = Find(effect);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    const ObjectHandle component = record->owner.component;
    auto advanced = host_->AdvanceSimulation(*record->instance, ticks, deltaTime);
    (void)DeliverDeferredCalls();
    NotifyEffectTicked(component);
    return advanced;
}

Result<void> PlumeWorldSubsystem::AdvanceEffectByTime(PlumeEffectHandle effect, float seconds,
                                                      float deltaTime) noexcept {
    if (inGroupTick_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    EffectRecord* record = Find(effect);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    const ObjectHandle component = record->owner.component;
    auto advanced = host_->AdvanceSimulationByTime(*record->instance, seconds, deltaTime);
    (void)DeliverDeferredCalls();
    NotifyEffectTicked(component);
    return advanced;
}

Result<uint64> PlumeWorldSubsystem::BeginEffectActivation(PlumeEffectHandle effect) noexcept {
    EffectRecord* record = Find(effect);
    if (record == nullptr) {
        return Result<uint64>::Failure(ErrorCode::StaleHandle);
    }

    return Result<uint64>::Success(++record->activation);
}

Result<uint32> PlumeWorldSubsystem::EffectPhase(PlumeEffectHandle effect) const noexcept {
    const EffectRecord* record = Find(effect);
    if (record == nullptr) {
        return Result<uint32>::Failure(ErrorCode::StaleHandle);
    }

    return Result<uint32>::Success(record->phase);
}

Result<uint32> PlumeWorldSubsystem::PlacedPhase(PlumeEffectHandle effect) const noexcept {
    const EffectRecord* record = Find(effect);
    if (record == nullptr) {
        return Result<uint32>::Failure(ErrorCode::StaleHandle);
    }

    return Result<uint32>::Success(record->placed);
}

void PlumeWorldSubsystem::RelocateEffects() noexcept {
    ++deferNotices_;
    for (usize index = 0; index < effects_.Size(); ++index) {
        if (!effects_[index].live) {
            continue;
        }

        const PlumeEffectHandle effect{static_cast<uint32>(index), effects_[index].generation};
        // 미룬 컬렉션 다시 묶기(12.12.8절 — 실패는 Error 로그와 완료, 알림은 모은다).
        if (effects_[index].collectionsPending) {
            (void)ApplyEffectCollections(effects_[index]);
        }

        // solo를 먼저 맞춘다: home으로 돌아온 인스턴스는 같은 경계에서 원하는 phase로 간다.
        if (effects_[index].solo != effects_[index].instance->IsForcedSolo()) {
            ReconcileSolo(effect);
        }

        const EffectRecord& record = effects_[index];
        if (!record.live || record.phase == record.placed) {
            continue;
        }

        const uint32 phase = record.phase;
        if (auto moved = MoveEffect(effect, phase); !moved) {
            Log::Warning(LogEnginePlume,
                         "Plume effect of {System} was not moved to phase {Phase} ({Error})",
                         effects_[index].data->name.View(), phase, ErrorCodeName(moved.Error()));
        }
    }

    --deferNotices_;
    DispatchNotices();
}

void PlumeWorldSubsystem::ReconcileSolo(PlumeEffectHandle effect) noexcept {
    EffectRecord* record = Find(effect);
    if (record == nullptr) {
        return;
    }

    const bool solo = record->solo;
    auto set = host_->SetSolo(*record->instance, solo);
    if (set) {
        // solo 동안 다시 계산하지 않았으므로 home으로 돌아올 phase를 지금 정한다.
        if (!solo) {
            RefreshPhase(effect);
        }

        return;
    }

    // 알림은 부르는 쪽(RelocateEffects)이 모으므로 기록은 그대로 살아 있다.
    record = Find(effect);
    if (!record->soloWarned) {
        record->soloWarned = true;
        Log::Warning(LogEnginePlume,
                     "Plume effect of {System} solo mode was not changed to {Solo} ({Error})",
                     record->data->name.View(), solo, ErrorCodeName(set.Error()));
    }

    record->solo = record->instance->IsForcedSolo();
}

void PlumeWorldSubsystem::RefreshPhases() noexcept {
    for (usize index = 0; index < effects_.Size(); ++index) {
        const EffectRecord& record = effects_[index];
        if (!record.live || record.solo) {
            continue;
        }

        RefreshPhase(PlumeEffectHandle{static_cast<uint32>(index), record.generation});
    }
}

void PlumeWorldSubsystem::RefreshPhase(PlumeEffectHandle effect) noexcept {
    const EffectRecord* record = Find(effect);
    if (record == nullptr || record->owner.phaseOf == nullptr || world_ == nullptr) {
        return;
    }

    // 함수는 읽기만 한다(PlumeEffectPhaseFn 계약) — 그래도 값을 복사해 부르고 기록을 다시 찾는다.
    const PlumeEffectOwner owner = record->owner;
    const uint32 phase = owner.phaseOf(*world_, owner.component);
    EffectRecord* refreshed = Find(effect);
    if (phase < PlumePhaseCount && refreshed != nullptr) {
        refreshed->phase = phase;
    }
}

void PlumeWorldSubsystem::RemoveEmptyEntries() noexcept {
    usize index = 0;
    while (index < batches_.Size()) {
        BatchEntry& entry = batches_[index];
        if (entry.effects != 0) {
            ++index;
            continue;
        }

        if (auto removed = host_->RemoveSystem(entry.batch); !removed) {
            // 알림 중인 묶음은 다음 기회에 지운다.
            if (removed.Error() != ErrorCode::WrongContext) {
                Log::Warning(LogEnginePlume,
                             "Empty Plume batch of {System} was not removed ({Error})",
                             entry.data->name.View(), ErrorCodeName(removed.Error()));
            }

            ++index;
            continue;
        }

        EstimateRecord* estimates = entry.estimates;
        (void)batches_.TryRemoveAtSwap(index);
        if (--estimates->batches == 0) {
            for (usize record = 0; record < estimates_.Size(); ++record) {
                if (estimates_[record].Get() == estimates) {
                    (void)estimates_.TryRemoveAtSwap(record);
                    break;
                }
            }
        }
    }
}

void PlumeWorldSubsystem::RemoveEmptyEntriesIfIdle() noexcept {
    if (host_ && !host_->IsFrameOpen() && !inGroupTick_ && deferNotices_ == 0) {
        RemoveEmptyEntries();
    }
}

void PlumeWorldSubsystem::SupplyTransforms(uint32 phase) noexcept {
    for (usize index = 0; index < effects_.Size(); ++index) {
        EffectRecord& record = effects_[index];
        if (!record.live || record.placed != phase || record.owner.component.IsNull() ||
            record.instance->Batch() != record.home) {
            continue;
        }

        // SceneComponent가 아니거나 사라진 컴포넌트는 변환을 넣지 않는다.
        bool scene = false;
        ObjectHandle actor;
        auto transform = world_->With<SceneComponent>(record.owner.component,
                                                      [&](SceneComponent& component) noexcept {
                                                          scene = true;
                                                          actor = component.GetOwner();
                                                          return component.TryWorldTransform();
                                                      });
        if (!scene) {
            continue;
        }

        Result<void> set = transform ? record.instance->SetTransform(transform.Value())
                                     : Result<void>::Failure(transform.Error());
        if (!set && !record.transformWarned) {
            record.transformWarned = true;
            Log::Warning(LogEnginePlume,
                         "Plume effect of {System} keeps its previous transform: the owner world "
                         "transform is not usable ({Error})",
                         record.data->name.View(), ErrorCodeName(set.Error()));
        }

        // 첫 tick 전이면 소유자 속도를 다시 넣는다(UE 첫 tick이 OwnerActor->GetVelocity를 읽는다 —
        // 8.22.12절 PU5h3b1). 못 읽으면 지난 값(활성 때 값)을 두고 한 번 경고한다.
        if (record.instance->HasPreviousLocation()) {
            continue;
        }

        auto velocity = ReadOwnerVelocity(*world_, actor);
        Result<void> stored = velocity ? record.instance->SetOwnerVelocity(velocity.Value())
                                       : Result<void>::Failure(velocity.Error());
        if (!stored && !record.velocityWarned) {
            record.velocityWarned = true;
            Log::Warning(LogEnginePlume,
                         "Plume effect of {System} keeps its previous owner velocity: the owner "
                         "actor velocity is not usable ({Error})",
                         record.data->name.View(), ErrorCodeName(stored.Error()));
        }
    }
}

void PlumeWorldSubsystem::OnInstanceComplete(PlumeEffectHandle effect) noexcept {
    const EffectRecord* record = Find(effect);
    if (record == nullptr) {
        return;
    }

    const uint64 activation = record->activation;
    if (!inGroupTick_ && deferNotices_ == 0) {
        Dispatch(effect, activation);
        return;
    }

    if (auto pushed = notices_.TryPushBack(PendingNotice{effect, activation}); !pushed) {
        Log::Error(LogEnginePlume, "Plume effect completion notice was dropped ({Error})",
                   ErrorCodeName(pushed.Error()));
    }
}

void PlumeWorldSubsystem::Dispatch(PlumeEffectHandle effect, uint64 activation) noexcept {
    const EffectRecord* record = Find(effect);
    if (record == nullptr || record->owner.onComplete == nullptr || world_ == nullptr) {
        return;
    }

    // 받는 함수가 효과 표를 바꿀 수 있으므로 값을 복사해 부른다.
    const PlumeEffectOwner owner = record->owner;
    owner.onComplete(*world_, owner.component, effect, activation);
}

void PlumeWorldSubsystem::DispatchNotices() noexcept {
    if (inGroupTick_ || deferNotices_ != 0 || dispatching_) {
        return;
    }

    // 받는 함수 안에서 생긴 알림(옮기기 중 모은 것)도 끝에 붙으므로 크기를 매번 본다. 다시 들어온
    // 호출은 위에서 돌아가고 이 반복이 마저 보낸다.
    dispatching_ = true;
    for (usize index = 0; index < notices_.Size(); ++index) {
        const PendingNotice notice = notices_[index];
        Dispatch(notice.effect, notice.activation);
    }

    notices_.Clear();
    dispatching_ = false;
}

void PlumeWorldSubsystem::NotifyInstancesTicked() noexcept {
    // 호스트가 없어졌으면(완료 처리기가 정리를 일으킴) 부르지 않는다.
    if (sceneBridge_ != nullptr && host_) {
        sceneBridge_->OnInstancesTicked();
    }
}

void PlumeWorldSubsystem::NotifyEffectTicked(ObjectHandle component) noexcept {
    if (sceneBridge_ != nullptr && host_) {
        sceneBridge_->OnEffectTicked(component);
    }
}

void PlumeWorldSubsystem::RunPhase(uint32 phase, const TickContext& context) noexcept {
    // 컬렉션 값 반영(12.12.7절 — PUD536): 프레임 처음 일 앞, CVar가 참이면 phase마다.
    if (phase == 0 || engine_plume_variables::CollectionsPublishEveryPhaseVar.GetOrDefault()) {
        if (PlumeCollectionSubsystem* collections =
                world_->GetSubsystem<PlumeCollectionSubsystem>()) {
            collections->PublishAll();
        }
    }

    if (phase == 0) {
        frameIndex_ = context.frameIndex;
        frameDeltaSeconds_ = static_cast<float>(context.deltaSeconds);
        if (host_->IsFrameOpen()) {
            // 앞 프레임의 마지막 항목이 돌지 않았다(꺼짐·해제) — 닫고 프레임 끝 일을 한다.
            (void)host_->EndFrame();
            RemoveEmptyEntries();
        }

        RefreshPhases();
        RelocateEffects();
        // 캐시만 쥔 UV 매핑을 지운다(9.20.9절 — UE CanBeDestroyed).
        uvMappings_->Trim();
        if (auto begun = host_->BeginFrame(static_cast<float>(context.deltaSeconds)); !begun) {
            if (!beginWarned_) {
                beginWarned_ = true;
                Log::Warning(LogEnginePlume, "Plume frame was not opened ({Error})",
                             ErrorCodeName(begun.Error()));
            }

            return;
        }
    }

    if (!host_->IsFrameOpen()) {
        return;
    }

    phaseCursor_ = static_cast<int32>(phase);
    // 공유 skinning 항목을 묶음 일보다 먼저 tick한다(9.21.5절 tick 차례 — phase 0에는 항목 tick이
    // 없다).
    if (phase != 0) {
        skinningData_->TickEntriesInPhase(*world_, phase, frameIndex_);
    }

    SupplyTransforms(phase);
    inGroupTick_ = true;
    auto ticked = host_->TickGroup(phase);
    inGroupTick_ = false;
    if (!ticked && !tickWarned_) {
        tickWarned_ = true;
        Log::Warning(LogEnginePlume, "Plume phase {Phase} did not tick ({Error})", phase,
                     ErrorCodeName(ticked.Error()));
    }

    // 이 phase 무리가 넣은 호출을 완료 알림 앞에 보낸다(9.15.5절 — handler가 정리를 일으키면
    // 호스트가 없어진다).
    (void)DeliverDeferredCalls();
    if (!host_) {
        return;
    }

    DispatchNotices();
    if (!host_) {
        return;
    }

    // 이 phase에 tick한 효과의 렌더 경계를 장면 표현이 갱신한다(10.18.4절).
    NotifyInstancesTicked();
    if (!host_) {
        return;
    }

    if (phase == PlumeLastPhase) {
        (void)host_->EndFrame();
        RelocateEffects();
        RemoveEmptyEntries();
        // 프레임 끝: 위 자리에서 남은 것(프레임 밖 호출)을 비운다.
        (void)DeliverDeferredCalls();
    }
}

void PlumeWorldSubsystem::OnFrameEnd(World& world, const TickContext& context) noexcept {
    static_cast<void>(world);
    static_cast<void>(context);
    if (cleanedUp_ || !host_) {
        return;
    }

    // 프레임 끝에는 호스트 Tick·알림이 없다. 실패하면 남은 일은 다음 앞 tick이 한다.
    if (auto ran = host_->RunPortFrameEnd(); !ran && !frameEndWarned_) {
        frameEndWarned_ = true;
        Log::Warning(LogEnginePlume,
                     "Plume port frame end did not run ({Error}); the next tick finishes the work",
                     ErrorCodeName(ran.Error()));
    }
}

void PlumeWorldSubsystem::OnTickFunction(World& world, uint8 function,
                                         const TickContext& context) noexcept {
    static_cast<void>(world);
    if (cleanedUp_ || !host_ || function >= PlumePhaseCount) {
        return;
    }

    RunPhase(function, context);
}

} // namespace rocks
